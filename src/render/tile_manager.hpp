#pragma once

#include "camera.hpp"

#include <GL/glew.h>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <list>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace gme::render {

struct TileKey {
  int z = 0;
  int x = 0;
  int y = 0;

  bool operator==(const TileKey& other) const {
    return z == other.z && x == other.x && y == other.y;
  }
  bool operator<(const TileKey& other) const;
};

class TileManager {
 public:
  // Primary source is the LAN tile service used by map/basemap/index.html; the
  // internet fallback is only touched when that service cannot supply a tile.
  explicit TileManager(
      std::size_t memoryCapacity = 192,
      std::string urlTemplate = "http://172.16.11.101:28080/tiles/{z}/{x}/{y}.png?v=2");
  ~TileManager();

  TileManager(const TileManager&) = delete;
  TileManager& operator=(const TileManager&) = delete;

  // Only the OpenGL/main thread may call these three functions.
  void setVisibleTiles(const std::vector<TileKey>& visible);
  void processCompleted();
  GLuint textureFor(const TileKey& key);
  // Switches the online tile source for subsequent requests; local disk tiles
  // are always tried first, so a missing mirror tile falls back to this URL.
  void setUrlTemplate(std::string urlTemplate);
  // Stops workers and deletes textures; must run while the GL context is current.
  void shutdown();

  static std::vector<TileKey> visibleTiles(const Camera& camera, int maximumZoom = 19);
  static void worldBounds(const TileKey& key, Vec2& minimum, Vec2& maximum);

 private:
  struct Request {
    TileKey key;
    std::uint64_t generation = 0;
    std::string urlTemplate;
    std::string fallbackUrlTemplate;
  };
  struct Completion {
    TileKey key;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
    bool success = false;
  };
  struct CacheEntry {
    GLuint texture = 0;
    std::list<TileKey>::iterator lruPosition;
  };

  void workerLoop();
  Completion fetch(const Request& request);
  bool download(const std::string& urlTemplate, const TileKey& key,
                Completion& completion, std::string& bytes) const;
  std::filesystem::path diskPath(const TileKey& key) const;
  bool readDisk(const TileKey& key, Completion& completion) const;
  void writeDisk(const TileKey& key, const std::string& bytes) const;
  void enqueue(const TileKey& key);
  void touch(CacheEntry& entry, const TileKey& key);
  void trimCache();

  const std::size_t memoryCapacity_;
  std::string urlTemplate_;
  std::string fallbackUrlTemplate_;
  const std::filesystem::path cacheDirectory_;
  std::atomic<bool> stopping_{false};
  bool shutdownDone_ = false;
  std::vector<std::thread> workers_;

  mutable std::mutex mutex_;
  std::condition_variable queueCondition_;
  std::deque<Request> pending_;
  std::set<TileKey> requested_;
  std::set<TileKey> desired_;
  std::vector<Completion> completed_;
  std::uint64_t generation_ = 1;

  // Texture creation, use and destruction are confined to the main thread.
  std::map<TileKey, CacheEntry> cache_;
  std::list<TileKey> lru_;
};

}  // namespace gme::render
