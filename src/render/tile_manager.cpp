#include "tile_manager.hpp"

#include <curl/curl.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace gme::render {
namespace {
constexpr std::size_t kMaximumDownloadBytes = 16U * 1024U * 1024U;
constexpr long kConnectTimeoutSeconds = 5;
constexpr long kTransferTimeoutSeconds = 15;

std::filesystem::path defaultCacheDirectory() {
  // GME_TILE_DIR points the tile cache at a project-local mirror, e.g.
  // map/basemap/tiles, so a checked-out tile set works without network access.
  if (const char* overrideDir = std::getenv("GME_TILE_DIR");
      overrideDir != nullptr && overrideDir[0] != '\0') {
    return std::filesystem::path(overrideDir);
  }
  // Running from the repository root (or build/ and build-debug/) should pick
  // up the bundled mirror automatically.
  std::error_code error;
  const std::filesystem::path candidates[] = {
      std::filesystem::path("map") / "basemap" / "tiles",
      std::filesystem::path("..") / "map" / "basemap" / "tiles",
  };
  for (const std::filesystem::path& candidate : candidates) {
    if (std::filesystem::is_directory(candidate, error)) {
      const std::filesystem::path absolute = std::filesystem::absolute(candidate, error);
      return error ? candidate : absolute;
    }
    error.clear();
  }
  if (const char* home = std::getenv("HOME")) {
    return std::filesystem::path(home) / ".cache" / "gps_map_editor" / "tiles";
  }
  return std::filesystem::temp_directory_path() / "gps_map_editor" / "tiles";
}

class CurlProcessState {
 public:
  static void acquire() {
    std::lock_guard<std::mutex> lock(mutex());
    if (users()++ == 0 && curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
      --users();
      throw std::runtime_error("curl_global_init failed");
    }
  }

  static void release() {
    std::lock_guard<std::mutex> lock(mutex());
    if (users() == 0) return;
    if (--users() == 0) curl_global_cleanup();
  }

 private:
  static std::mutex& mutex() {
    static std::mutex value;
    return value;
  }
  static std::size_t& users() {
    static std::size_t value = 0;
    return value;
  }
};

std::size_t appendDownload(char* data, std::size_t size, std::size_t count, void* userData) {
  const std::size_t bytes = size * count;
  auto& output = *static_cast<std::string*>(userData);
  if (bytes > kMaximumDownloadBytes || output.size() > kMaximumDownloadBytes - bytes) return 0;
  output.append(data, bytes);
  return bytes;
}

std::string tileUrl(std::string url, const TileKey& key) {
  const std::array<std::pair<const char*, std::string>, 3> replacements{{
      {"{z}", std::to_string(key.z)},
      {"{x}", std::to_string(key.x)},
      {"{y}", std::to_string(key.y)},
  }};
  for (const auto& replacement : replacements) {
    std::size_t position = 0;
    while ((position = url.find(replacement.first, position)) != std::string::npos) {
      url.replace(position, std::char_traits<char>::length(replacement.first), replacement.second);
      position += replacement.second.size();
    }
  }
  return url;
}

bool decodeImage(const std::string& bytes, int& width, int& height,
                 std::vector<std::uint8_t>& rgba) {
  if (bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return false;
  }
  int channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(
      reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()),
      &width, &height, &channels, STBI_rgb_alpha);
  if (!pixels || width <= 0 || height <= 0) {
    stbi_image_free(pixels);
    return false;
  }
  const std::size_t size = static_cast<std::size_t>(width) *
                           static_cast<std::size_t>(height) * 4U;
  rgba.assign(pixels, pixels + size);
  stbi_image_free(pixels);
  return true;
}

GLuint uploadTexture(int width, int height, const std::vector<std::uint8_t>& rgba) {
  GLuint texture = 0;
  glGenTextures(1, &texture);
  if (texture == 0) return 0;
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
               rgba.data());
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  return texture;
}

std::vector<std::uint8_t> placeholderPixels() {
  // A two-tone placeholder makes failed downloads distinguishable from pending tiles.
  return {
      78, 82, 88, 255, 104, 108, 114, 255,
      104, 108, 114, 255, 78, 82, 88, 255,
  };
}
}  // namespace

bool TileKey::operator<(const TileKey& other) const {
  if (z != other.z) return z < other.z;
  if (x != other.x) return x < other.x;
  return y < other.y;
}

TileManager::TileManager(std::size_t memoryCapacity, std::string urlTemplate)
    : memoryCapacity_(std::max<std::size_t>(8, memoryCapacity)),
      urlTemplate_(std::move(urlTemplate)),
      fallbackUrlTemplate_("https://tile.openstreetmap.org/{z}/{x}/{y}.png"),
      cacheDirectory_(defaultCacheDirectory()) {
  if (const char* overrideUrl = std::getenv("GME_TILE_URL");
      overrideUrl != nullptr && overrideUrl[0] != '\0') {
    urlTemplate_ = overrideUrl;
  }
  // Empty GME_TILE_FALLBACK_URL disables the internet fallback (offline tests).
  if (const char* fallbackUrl = std::getenv("GME_TILE_FALLBACK_URL");
      fallbackUrl != nullptr) {
    fallbackUrlTemplate_ = fallbackUrl;
  }
  std::error_code error;
  std::filesystem::create_directories(cacheDirectory_, error);
  CurlProcessState::acquire();
  try {
    workers_.reserve(2);
    for (int i = 0; i < 2; ++i) workers_.emplace_back(&TileManager::workerLoop, this);
  } catch (...) {
    stopping_.store(true);
    queueCondition_.notify_all();
    for (std::thread& worker : workers_) {
      if (worker.joinable()) worker.join();
    }
    CurlProcessState::release();
    throw;
  }
}

TileManager::~TileManager() { shutdown(); }

void TileManager::shutdown() {
  if (shutdownDone_) return;
  shutdownDone_ = true;
  stopping_.store(true);
  queueCondition_.notify_all();
  for (std::thread& worker : workers_) {
    if (worker.joinable()) worker.join();
  }
  workers_.clear();
  CurlProcessState::release();
  for (const auto& item : cache_) {
    if (item.second.texture != 0) glDeleteTextures(1, &item.second.texture);
  }
  cache_.clear();
  lru_.clear();
}

void TileManager::setVisibleTiles(const std::vector<TileKey>& visible) {
  const std::set<TileKey> next(visible.begin(), visible.end());
  std::lock_guard<std::mutex> lock(mutex_);
  if (next == desired_) return;
  desired_ = next;
  ++generation_;
  for (auto request = pending_.begin(); request != pending_.end();) {
    if (request->generation != generation_ && desired_.count(request->key) == 0) {
      requested_.erase(request->key);
      request = pending_.erase(request);
    } else {
      request->generation = generation_;
      ++request;
    }
  }
}

void TileManager::processCompleted() {
  std::vector<Completion> completed;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    completed.swap(completed_);
    for (const Completion& result : completed) requested_.erase(result.key);
  }

  for (Completion& result : completed) {
    const auto existing = cache_.find(result.key);
    if (existing != cache_.end()) {
      touch(existing->second, result.key);
      continue;
    }
    if (!result.success) {
      result.width = 2;
      result.height = 2;
      result.rgba = placeholderPixels();
    }
    CacheEntry entry;
    entry.texture = uploadTexture(result.width, result.height, result.rgba);
    lru_.push_front(result.key);
    entry.lruPosition = lru_.begin();
    cache_.emplace(result.key, entry);
  }
  trimCache();
}

GLuint TileManager::textureFor(const TileKey& key) {
  const auto found = cache_.find(key);
  if (found != cache_.end()) {
    touch(found->second, key);
    return found->second.texture;
  }
  enqueue(key);
  return 0;
}

void TileManager::setUrlTemplate(std::string urlTemplate) {
  std::lock_guard<std::mutex> lock(mutex_);
  urlTemplate_ = std::move(urlTemplate);
}

void TileManager::enqueue(const TileKey& key) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_.load() || requested_.count(key) != 0) return;
    requested_.insert(key);
    pending_.push_back({key, generation_, urlTemplate_, fallbackUrlTemplate_});
  }
  queueCondition_.notify_one();
}

void TileManager::touch(CacheEntry& entry, const TileKey& key) {
  lru_.splice(lru_.begin(), lru_, entry.lruPosition);
  entry.lruPosition = lru_.begin();
  (void)key;
}

void TileManager::trimCache() {
  while (cache_.size() > memoryCapacity_ && !lru_.empty()) {
    const TileKey key = lru_.back();
    const auto found = cache_.find(key);
    if (found != cache_.end()) {
      if (found->second.texture != 0) glDeleteTextures(1, &found->second.texture);
      cache_.erase(found);
    }
    lru_.pop_back();
  }
}

void TileManager::workerLoop() {
  while (true) {
    Request request;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      queueCondition_.wait(lock, [this] { return stopping_.load() || !pending_.empty(); });
      if (stopping_.load()) return;
      request = pending_.front();
      pending_.pop_front();
      if (request.generation != generation_ && desired_.count(request.key) == 0) {
        requested_.erase(request.key);
        continue;
      }
    }

    Completion result = fetch(request);
    std::lock_guard<std::mutex> lock(mutex_);
    if (!stopping_.load()) {
      result.key = request.key;
      completed_.push_back(std::move(result));
    }
  }
}

TileManager::Completion TileManager::fetch(const Request& request) {
  Completion result;
  result.key = request.key;
  if (readDisk(request.key, result)) return result;

  std::string bytes;
  if (!request.urlTemplate.empty() &&
      download(request.urlTemplate, request.key, result, bytes)) {
    result.success = true;
    writeDisk(request.key, bytes);
    return result;
  }
  if (!request.fallbackUrlTemplate.empty() &&
      download(request.fallbackUrlTemplate, request.key, result, bytes)) {
    result.success = true;
    // Internet fallback tiles are not persisted so the local mirror keeps
    // containing only the LAN tile set.
    return result;
  }
  result.success = false;
  result.rgba.clear();
  return result;
}

bool TileManager::download(const std::string& urlTemplate, const TileKey& key,
                           Completion& completion, std::string& bytes) const {
  const std::string url = tileUrl(urlTemplate, key);
  bytes.clear();
  char errorBuffer[CURL_ERROR_SIZE]{};
  CURL* curl = curl_easy_init();
  if (curl == nullptr) return false;
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "gps_map_editor/1.0");
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 3L);
  curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, kConnectTimeoutSeconds);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, kTransferTimeoutSeconds);
  curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, errorBuffer);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, &appendDownload);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &bytes);
  const CURLcode status = curl_easy_perform(curl);
  long httpStatus = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpStatus);
  curl_easy_cleanup(curl);
  return status == CURLE_OK && httpStatus == 200 &&
         decodeImage(bytes, completion.width, completion.height, completion.rgba);
}

std::filesystem::path TileManager::diskPath(const TileKey& key) const {
  return cacheDirectory_ / std::to_string(key.z) / std::to_string(key.x) /
         (std::to_string(key.y) + ".png");
}

bool TileManager::readDisk(const TileKey& key, Completion& completion) const {
  const std::filesystem::path path = diskPath(key);
  std::error_code error;
  if (!std::filesystem::is_regular_file(path, error)) return false;
  const auto fileSize = std::filesystem::file_size(path, error);
  if (error || fileSize == 0 || fileSize > kMaximumDownloadBytes) return false;

  std::ifstream input(path, std::ios::binary);
  if (!input) return false;
  std::string bytes(static_cast<std::size_t>(fileSize), '\0');
  input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  if (!input || !decodeImage(bytes, completion.width, completion.height, completion.rgba)) {
    return false;
  }
  completion.success = true;
  return true;
}

void TileManager::writeDisk(const TileKey& key, const std::string& bytes) const {
  const std::filesystem::path path = diskPath(key);
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  if (error) return;

  static std::atomic<std::uint64_t> temporaryCounter{0};
  const std::filesystem::path temporary =
      path.string() + ".tmp." + std::to_string(temporaryCounter.fetch_add(1));
  {
    std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
    if (!output) return;
    output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!output) {
      output.close();
      std::filesystem::remove(temporary, error);
      return;
    }
  }
  std::filesystem::rename(temporary, path, error);
  if (error) std::filesystem::remove(temporary, error);
}

std::vector<TileKey> TileManager::visibleTiles(const Camera& camera, int maximumZoom) {
  std::vector<TileKey> result;
  if (!std::isfinite(camera.pixelsPerMeter) || camera.pixelsPerMeter <= 0.0) return result;
  const int zoom = std::clamp(maximumZoom, 0, 19);
  const double zoomValue = std::log2(camera.pixelsPerMeter * kWebMercatorWorldSize / 256.0);
  const int z = std::clamp(static_cast<int>(std::floor(zoomValue + 0.5)), 0, zoom);
  const int tileCount = 1 << z;
  const double tileSpan = kWebMercatorWorldSize / static_cast<double>(tileCount);

  const Vec2 topLeft = camera.screenToWorld({0.0, 0.0});
  const Vec2 bottomRight = camera.screenToWorld(
      {static_cast<double>(camera.viewportWidth), static_cast<double>(camera.viewportHeight)});
  const double left = std::max(-kWebMercatorOriginShift, std::min(topLeft.x, bottomRight.x));
  const double right = std::min(kWebMercatorOriginShift, std::max(topLeft.x, bottomRight.x));
  const double bottom = std::max(-kWebMercatorOriginShift, std::min(topLeft.y, bottomRight.y));
  const double top = std::min(kWebMercatorOriginShift, std::max(topLeft.y, bottomRight.y));
  if (left > right || bottom > top || right <= -kWebMercatorOriginShift ||
      left >= kWebMercatorOriginShift || top <= -kWebMercatorOriginShift ||
      bottom >= kWebMercatorOriginShift) {
    return result;
  }

  const double epsilon = tileSpan * 1.0e-9;
  const int minimumX = std::clamp(
      static_cast<int>(std::floor((left + kWebMercatorOriginShift) / tileSpan)), 0,
      tileCount - 1);
  const int maximumX = std::clamp(
      static_cast<int>(std::floor((right - epsilon + kWebMercatorOriginShift) / tileSpan)), 0,
      tileCount - 1);
  const int minimumY = std::clamp(
      static_cast<int>(std::floor((kWebMercatorOriginShift - top) / tileSpan)), 0,
      tileCount - 1);
  const int maximumY = std::clamp(
      static_cast<int>(std::floor((kWebMercatorOriginShift - bottom - epsilon) / tileSpan)), 0,
      tileCount - 1);
  result.reserve(static_cast<std::size_t>(maximumX - minimumX + 1) *
                 static_cast<std::size_t>(maximumY - minimumY + 1));
  for (int y = minimumY; y <= maximumY; ++y) {
    for (int x = minimumX; x <= maximumX; ++x) result.push_back({z, x, y});
  }
  return result;
}

void TileManager::worldBounds(const TileKey& key, Vec2& minimum, Vec2& maximum) {
  if (key.z < 0 || key.z >= 30) {
    minimum = {};
    maximum = {};
    return;
  }
  const double tileSpan = kWebMercatorWorldSize / static_cast<double>(1U << key.z);
  minimum.x = -kWebMercatorOriginShift + key.x * tileSpan;
  maximum.x = minimum.x + tileSpan;
  maximum.y = kWebMercatorOriginShift - key.y * tileSpan;
  minimum.y = maximum.y - tileSpan;
}

}  // namespace gme::render
