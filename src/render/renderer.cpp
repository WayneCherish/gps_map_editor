#include "render/renderer.hpp"

#include "core/geo.hpp"
#include "core/geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>

namespace gme::render {
namespace {

constexpr const char* kSolidVertexShader = R"(#version 330 core
layout(location = 0) in vec2 position;
uniform vec2 viewport;
void main() {
  vec2 ndc = vec2((position.x / viewport.x) * 2.0 - 1.0,
                  1.0 - (position.y / viewport.y) * 2.0);
  gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

constexpr const char* kSolidFragmentShader = R"(#version 330 core
uniform vec4 color;
out vec4 fragmentColor;
void main() { fragmentColor = color; }
)";

constexpr const char* kTileVertexShader = R"(#version 330 core
layout(location = 0) in vec2 position;
layout(location = 1) in vec2 texCoord;
uniform vec2 viewport;
out vec2 uv;
void main() {
  uv = texCoord;
  vec2 ndc = vec2((position.x / viewport.x) * 2.0 - 1.0,
                  1.0 - (position.y / viewport.y) * 2.0);
  gl_Position = vec4(ndc, 0.0, 1.0);
}
)";

constexpr const char* kTileFragmentShader = R"(#version 330 core
in vec2 uv;
uniform sampler2D tileTexture;
out vec4 fragmentColor;
void main() { fragmentColor = texture(tileTexture, uv); }
)";

GLuint compileShader(GLenum type, const char* source) {
  const GLuint shader = glCreateShader(type);
  glShaderSource(shader, 1, &source, nullptr);
  glCompileShader(shader);
  GLint status = GL_FALSE;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
  if (status != GL_TRUE) {
    char log[1024]{};
    glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
    glDeleteShader(shader);
    throw std::runtime_error(std::string("shader compilation failed: ") + log);
  }
  return shader;
}

GLuint linkProgram(const char* vertexSource, const char* fragmentSource) {
  const GLuint vertex = compileShader(GL_VERTEX_SHADER, vertexSource);
  const GLuint fragment = compileShader(GL_FRAGMENT_SHADER, fragmentSource);
  const GLuint program = glCreateProgram();
  glAttachShader(program, vertex);
  glAttachShader(program, fragment);
  glLinkProgram(program);
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  GLint status = GL_FALSE;
  glGetProgramiv(program, GL_LINK_STATUS, &status);
  if (status != GL_TRUE) {
    char log[1024]{};
    glGetProgramInfoLog(program, sizeof(log), nullptr, log);
    glDeleteProgram(program);
    throw std::runtime_error(std::string("shader link failed: ") + log);
  }
  return program;
}

std::vector<Vec2> toWebMercator(const std::vector<GeoPoint>& points) {
  std::vector<Vec2> result;
  result.reserve(points.size());
  for (const auto& point : points) {
    result.push_back(wgs84ToWebMercator(point.latitudeDeg, point.longitudeDeg));
  }
  return result;
}

std::array<float, 4> attributeColor(const std::string& key) {
  if (key == "stop") return {1.00F, 0.24F, 0.24F, 1.0F};
  if (key == "gate") return {1.00F, 0.55F, 0.10F, 1.0F};
  if (key == "berth_wait") return {0.98F, 0.88F, 0.20F, 1.0F};
  if (key == "lane_change_start") return {0.20F, 0.90F, 0.85F, 1.0F};
  if (key == "lane_change_end") return {0.30F, 0.55F, 1.00F, 1.0F};
  if (key == "unload") return {0.30F, 0.85F, 0.35F, 1.0F};
  if (key == "charge") return {0.78F, 0.45F, 1.00F, 1.0F};
  return {0.90F, 0.90F, 0.90F, 1.0F};
}

std::array<float, 4> poiColor(const std::string& type) {
  if (type == "parking") return {0.30F, 0.85F, 0.35F, 1.0F};
  if (type == "gate_wait") return {1.00F, 0.55F, 0.10F, 1.0F};
  if (type == "charge") return {0.78F, 0.45F, 1.00F, 1.0F};
  return {0.45F, 0.78F, 1.00F, 1.0F};
}

}  // namespace

Renderer::Renderer() = default;

Renderer::~Renderer() { shutdown(); }

void Renderer::shutdown() {
  if (solidProgram_ != 0 || tileProgram_ != 0) releaseGraphics();
  textRenderer_.shutdown();
  tileManager_.shutdown();
}

void Renderer::resize(int framebufferWidth, int framebufferHeight) {
  width_ = std::max(1, framebufferWidth);
  height_ = std::max(1, framebufferHeight);
  if (solidProgram_ == 0) initializeGraphics();
}

void Renderer::setTileUrl(const std::string& url) { tileManager_.setUrlTemplate(url); }

void Renderer::initializeGraphics() {
  solidProgram_ = linkProgram(kSolidVertexShader, kSolidFragmentShader);
  tileProgram_ = linkProgram(kTileVertexShader, kTileFragmentShader);

  solidViewportUniform_ = glGetUniformLocation(solidProgram_, "viewport");
  solidColorUniform_ = glGetUniformLocation(solidProgram_, "color");
  tileViewportUniform_ = glGetUniformLocation(tileProgram_, "viewport");
  tileTextureUniform_ = glGetUniformLocation(tileProgram_, "tileTexture");

  glGenVertexArrays(1, &solidVertexArray_);
  glGenBuffers(1, &solidVertexBuffer_);
  glBindVertexArray(solidVertexArray_);
  glBindBuffer(GL_ARRAY_BUFFER, solidVertexBuffer_);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);

  glGenVertexArrays(1, &tileVertexArray_);
  glGenBuffers(1, &tileVertexBuffer_);
  glBindVertexArray(tileVertexArray_);
  glBindBuffer(GL_ARRAY_BUFFER, tileVertexBuffer_);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(TileVertex), nullptr);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(TileVertex),
                        reinterpret_cast<const void*>(sizeof(float) * 2));

  glBindVertexArray(0);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void Renderer::releaseGraphics() {
  if (solidVertexBuffer_ != 0) glDeleteBuffers(1, &solidVertexBuffer_);
  if (solidVertexArray_ != 0) glDeleteVertexArrays(1, &solidVertexArray_);
  if (tileVertexBuffer_ != 0) glDeleteBuffers(1, &tileVertexBuffer_);
  if (tileVertexArray_ != 0) glDeleteVertexArrays(1, &tileVertexArray_);
  if (solidProgram_ != 0) glDeleteProgram(solidProgram_);
  if (tileProgram_ != 0) glDeleteProgram(tileProgram_);
  solidVertexBuffer_ = 0;
  solidVertexArray_ = 0;
  tileVertexBuffer_ = 0;
  tileVertexArray_ = 0;
  solidProgram_ = 0;
  tileProgram_ = 0;
}

void Renderer::render(const Document& document, const Camera& camera,
                      const RenderState& state, const std::string& statusText,
                      const std::string& helpText, const std::string& inputText,
                      const std::string& shortcutText, const std::string& routeText) {
  if (solidProgram_ == 0) initializeGraphics();

  glViewport(0, 0, width_, height_);
  glClearColor(0.10F, 0.11F, 0.13F, 1.0F);
  glClear(GL_COLOR_BUFFER_BIT);

  if (state.showBaseMap) drawBaseMap(camera);
  drawDocument(document, camera, state);

  if (!statusText.empty()) {
    drawTextBlock(statusText, 10.0F, 10.0F, 15.0F, {0.92F, 0.94F, 0.97F, 1.0F});
  }
  if (!helpText.empty()) {
    drawTextBlock(helpText, 10.0F, 34.0F, 14.0F, {0.72F, 0.78F, 0.86F, 1.0F});
  }
  if (!routeText.empty()) {
    drawPanel(routeText, 10.0F, 10.0F, 14.0F, false);
  }
  if (!shortcutText.empty()) {
    drawPanel(shortcutText, 10.0F, 40.0F, 13.0F, true);
  }
  if (!inputText.empty()) {
    const float inputY = static_cast<float>(height_) - 30.0F;
    drawRect(0.0F, inputY - 6.0F, static_cast<float>(width_), 30.0F,
             {0.05F, 0.06F, 0.08F, 0.92F});
    drawTextBlock(inputText, 10.0F, inputY, 16.0F, {1.0F, 0.85F, 0.35F, 1.0F});
  }
}

void Renderer::drawBaseMap(const Camera& camera) {
  const std::vector<TileKey> visible = TileManager::visibleTiles(camera);
  tileManager_.setVisibleTiles(visible);
  tileManager_.processCompleted();

  for (const TileKey& key : visible) {
    Vec2 minimum;
    Vec2 maximum;
    TileManager::worldBounds(key, minimum, maximum);
    const Vec2 topLeft = camera.worldToScreen({minimum.x, maximum.y});
    const Vec2 bottomRight = camera.worldToScreen({maximum.x, minimum.y});
    const float x0 = static_cast<float>(topLeft.x);
    const float y0 = static_cast<float>(topLeft.y);
    const float x1 = static_cast<float>(bottomRight.x);
    const float y1 = static_cast<float>(bottomRight.y);

    const GLuint texture = tileManager_.textureFor(key);
    if (texture == 0) {
      drawRect(x0, y0, x1 - x0, y1 - y0, {0.18F, 0.19F, 0.21F, 1.0F});
      continue;
    }

    const TileVertex vertices[] = {
        {x0, y0, 0.0F, 0.0F}, {x1, y0, 1.0F, 0.0F}, {x1, y1, 1.0F, 1.0F},
        {x0, y0, 0.0F, 0.0F}, {x1, y1, 1.0F, 1.0F}, {x0, y1, 0.0F, 1.0F},
    };
    glUseProgram(tileProgram_);
    glUniform2f(tileViewportUniform_, static_cast<float>(width_),
                static_cast<float>(height_));
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(tileTextureUniform_, 0);
    glBindVertexArray(tileVertexArray_);
    glBindBuffer(GL_ARRAY_BUFFER, tileVertexBuffer_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sizeof(vertices)), vertices,
                 GL_DYNAMIC_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
  }
  glBindVertexArray(0);
}

void Renderer::drawDocument(const Document& document, const Camera& camera,
                            const RenderState& state) {
  int activeRoute = -1;
  if (!document.routes.empty()) {
    activeRoute =
        std::clamp(document.activeRoute, 0, static_cast<int>(document.routes.size()) - 1);
  }

  // Reverse (parking) points use their own colour so a backwards stretch is
  // obvious on the map. Class 5 in the speed palette marks points that are too
  // close to a track end for a 3-point curvature fit.
  const std::vector<Color> speedPalette = {
      {0.95F, 0.25F, 0.25F, 0.95F}, {0.98F, 0.55F, 0.15F, 0.95F},
      {0.98F, 0.85F, 0.20F, 0.95F}, {0.55F, 0.90F, 0.35F, 0.95F},
      {0.25F, 0.85F, 0.55F, 0.95F}, {0.60F, 0.62F, 0.68F, 0.90F},
  };

  for (std::size_t index = 0; index < document.routes.size(); ++index) {
    const Lane& route = document.routes[index];
    const bool active = static_cast<int>(index) == activeRoute;
    if (!active && !state.showOtherRoutes) continue;

    const std::vector<Vec2> centerline = toWebMercator(route.centerline);
    if (state.showBoundaries && active && !route.centerline.empty()) {
      const auto boundaries =
          generateBoundaries(route.centerline, route.width, document.origin);
      drawWorldPolyline(toWebMercator(boundaries.left), camera, 1.6F,
                        {0.35F, 0.75F, 1.0F, 0.85F});
      drawWorldPolyline(toWebMercator(boundaries.right), camera, 1.6F,
                        {0.35F, 0.75F, 1.0F, 0.85F});
    }

    const bool hasGuidance = route.guidance.size() == route.centerline.size();
    if (state.showCenterline && !centerline.empty()) {
      const float lineWidth = active ? 3.0F : 2.0F;
      std::vector<int> classes(centerline.size(), 0);
      bool colorised = false;

      if (state.showSpeedProfile && hasGuidance && active) {
        const double maxSpeed = std::max(1.0, route.speedLimitKph);
        for (std::size_t i = 0; i < classes.size(); ++i) {
          const PointGuidance& guidance = route.guidance[i];
          if (!guidance.curvatureValid) {
            classes[i] = 5;
          } else {
            const double ratio =
                std::clamp(guidance.speedLimitKph / maxSpeed, 0.0, 0.999);
            classes[i] = static_cast<int>(ratio * 5.0);
          }
        }
        drawColoredRuns(centerline, classes, camera, lineWidth, speedPalette,
                        speedPalette[5]);
        colorised = true;
      } else if (hasGuidance) {
        bool hasReverse = false;
        for (std::size_t i = 0; i < classes.size(); ++i) {
          if (route.guidance[i].reverse) {
            classes[i] = 1;
            hasReverse = true;
          }
        }
        if (hasReverse) {
          const Color forward = active ? Color{1.0F, 0.78F, 0.28F, 1.0F}
                                       : Color{0.45F, 0.72F, 1.0F, 0.55F};
          const Color backwards{1.00F, 0.35F, 0.85F, active ? 1.0F : 0.75F};
          drawColoredRuns(centerline, classes, camera, lineWidth,
                          std::vector<Color>{forward, backwards}, backwards);
          colorised = true;
        }
      }

      if (!colorised) {
        if (active) {
          drawWorldPolyline(centerline, camera, lineWidth,
                            state.laneSelected
                                ? std::array<float, 4>{1.0F, 0.62F, 0.20F, 1.0F}
                                : std::array<float, 4>{1.0F, 0.78F, 0.28F, 1.0F});
        } else {
          const bool charging = route.kind == "charge";
          drawWorldPolyline(centerline, camera, lineWidth,
                            charging ? std::array<float, 4>{0.72F, 0.50F, 1.0F, 0.65F}
                                     : std::array<float, 4>{0.45F, 0.72F, 1.0F, 0.55F});
        }
      }
    }

    if (active) drawAttributeMarkers(route.centerline, camera, 1.0F);

    if (state.showNodes && active) {
      for (std::size_t i = 0; i < centerline.size(); ++i) {
        const Vec2 screen = camera.worldToScreen(centerline[i]);
        const bool selected =
            std::find(state.selectedNodes.begin(), state.selectedNodes.end(),
                      static_cast<int>(i)) != state.selectedNodes.end();
        const bool reversePoint = hasGuidance && route.guidance[i].reverse;
        if (selected) {
          drawCircle(screen, 7.0F, {1.0F, 0.25F, 0.25F, 1.0F});
        } else if (reversePoint) {
          drawCircle(screen, 3.5F, {1.0F, 0.35F, 0.85F, 0.95F});
        } else {
          drawCircle(screen, 3.0F, {0.95F, 0.97F, 1.0F, 0.9F});
        }
      }
    }

    // First / last node markers: green start, red end.
    if (active && centerline.size() >= 2) {
      drawDiamond(camera.worldToScreen(centerline.front()), 8.0F,
                  {0.20F, 1.0F, 0.45F, 0.95F});
      drawDiamond(camera.worldToScreen(centerline.back()), 8.0F,
                  {1.0F, 0.30F, 0.30F, 0.95F});
    }

    // Guidance overlay: heading arrows plus the preview chords. Sampled so a
    // dense 0.2 m track does not turn into an unreadable blob.
    if (active && state.showGuidance && centerline.size() >= 2) {
      const std::size_t stride = std::max<std::size_t>(1, centerline.size() / 60);
      for (std::size_t i = 0; i + 1 < centerline.size(); i += stride) {
        const PointGuidance& guidance =
            hasGuidance ? route.guidance[i] : PointGuidance{};
        const Vec2 origin = camera.worldToScreen(centerline[i]);
        drawHeadingArrow(origin, guidance.headingDeg, 14.0F,
                         guidance.reverse ? Color{1.0F, 0.40F, 0.90F, 0.95F}
                                          : Color{0.35F, 1.0F, 0.95F, 0.95F});
        if (guidance.hasLookahead) {
          const Vec2 preview = camera.worldToScreen(wgs84ToWebMercator(
              guidance.lookahead.latitudeDeg, guidance.lookahead.longitudeDeg));
          drawScreenPolyline({origin, preview}, 1.2F, {0.30F, 0.85F, 1.0F, 0.55F});
          drawCircle(preview, 2.5F, {0.30F, 0.85F, 1.0F, 0.90F});
        }
      }
    }
  }

  drawPoiMarkers(document, camera);

  if (!state.alignPreview.empty()) {
    drawWorldPolyline(state.alignPreview, camera, 3.0F, {0.25F, 0.95F, 0.95F, 0.55F});
  }
  for (const Vec2& point : state.alignTrackPoints) {
    drawCircle(camera.worldToScreen(point), 6.0F, {1.0F, 0.35F, 0.35F, 0.95F});
  }
  for (const Vec2& point : state.alignMapPoints) {
    drawCircle(camera.worldToScreen(point), 6.0F, {0.30F, 1.0F, 0.55F, 0.95F});
  }

  // HiL consistency compare overlay: draw the actual vehicle trajectory with
  // per-segment colouring. Each segment is coloured red where its lateral
  // deviation exceeds the threshold, green where it is within tolerance.
  if (state.showCompare && !state.compareTrajectory.empty()) {
    const auto& traj = state.compareTrajectory;
    const auto& dev = state.compareLateralDev;
    const double thr = state.compareThreshold;

    // Build per-point class: 0 = within threshold (green), 1 = over (red).
    std::vector<int> classes;
    classes.reserve(traj.size());
    for (size_t i = 0; i < traj.size(); ++i) {
      double d = (i < dev.size()) ? std::abs(dev[i]) : 0.0;
      classes.push_back(d > thr ? 1 : 0);
    }

    const Color green{0.25F, 0.95F, 0.45F, 0.85F};
    const Color red{1.0F, 0.30F, 0.30F, 0.85F};
    drawColoredRuns(traj, classes, camera, 2.5F, {green, red}, green);

    // Draw a marker at the latest position, coloured by its local deviation.
    if (!traj.empty()) {
      const Vec2& last = traj.back();
      double last_dev = (!dev.empty()) ? std::abs(dev.back()) : 0.0;
      Color markerColor = (last_dev > thr) ? red : green;
      drawCircle(camera.worldToScreen(last), 6.0F, markerColor);
    }

    // Draw perpendicular deviation ticks at sampled positions to visualise
    // the magnitude and direction of the lateral offset.  Ticks are drawn
    // every N points to avoid clutter; each tick extends from the actual
    // position perpendicular to the local path tangent by the deviation
    // amount (screen-space scaled for visibility).
    drawDeviationTicks(traj, dev, thr, camera);
  }

  if (state.boxSelecting) {
    const float x = std::min(state.boxX0, state.boxX1);
    const float y = std::min(state.boxY0, state.boxY1);
    const float boxWidth = std::abs(state.boxX1 - state.boxX0);
    const float boxHeight = std::abs(state.boxY1 - state.boxY0);
    drawRect(x, y, boxWidth, boxHeight, {0.30F, 0.65F, 1.0F, 0.12F});
    const std::vector<Vec2> outline = {
        {x, y}, {x + boxWidth, y}, {x + boxWidth, y + boxHeight}, {x, y + boxHeight}, {x, y}};
    drawScreenPolyline(outline, 1.4F, {0.45F, 0.78F, 1.0F, 0.9F});
  }
}

void Renderer::drawAttributeMarkers(const std::vector<GeoPoint>& points,
                                    const Camera& camera, float alpha) {
  for (const GeoPoint& point : points) {
    if (point.attributes.empty()) continue;
    const Vec2 screen = camera.worldToScreen(
        wgs84ToWebMercator(point.latitudeDeg, point.longitudeDeg));
    for (std::size_t i = 0; i < point.attributes.size(); ++i) {
      std::array<float, 4> color = attributeColor(point.attributes[i]);
      color[3] *= alpha;
      const float radius = 6.0F + 2.5F * static_cast<float>(point.attributes.size() - 1 - i);
      drawCircle(screen, radius, color);
    }
  }
}

void Renderer::drawDiamond(Vec2 center, float radius, const Color& color) {
  const float cx = static_cast<float>(center.x);
  const float cy = static_cast<float>(center.y);
  const std::vector<Vertex> vertices = {
      {cx, cy - radius}, {cx + radius, cy}, {cx, cy + radius},
      {cx, cy - radius}, {cx - radius, cy}, {cx, cy + radius},
  };
  drawSolid(vertices, color);
}

void Renderer::drawPoiMarkers(const Document& document, const Camera& camera) {
  const std::string& activeTrack = document.lane().name;
  for (const Poi& poi : document.pois) {
    // Track-private POIs only show while their track is the active one.
    if (poi.scope == "track" && !poi.trackId.empty() && poi.trackId != activeTrack) continue;
    double latitude = poi.latitudeDeg;
    double longitude = poi.longitudeDeg;
    if (latitude == 0.0 && longitude == 0.0) {
      if (!document.origin.valid) continue;
      const EnuConverter converter(document.origin);
      const GeodeticPoint geo = converter.toGeodetic({poi.x, poi.y, 0.0});
      latitude = geo.latitudeDeg;
      longitude = geo.longitudeDeg;
    }
    const Vec2 screen = camera.worldToScreen(wgs84ToWebMercator(latitude, longitude));
    const Color color = poiColor(poi.type);
    drawDiamond(screen, 9.0F, color);
    if (!poi.id.empty()) {
      drawTextBlock(poi.id, screen.x + 12.0F, screen.y - 7.0F, 13.0F, color);
    }
  }
}

void Renderer::drawWorldPolyline(const std::vector<Vec2>& points, const Camera& camera,
                                 float width, const Color& color) {
  std::vector<Vec2> screen;
  screen.reserve(points.size());
  for (const Vec2 point : points) screen.push_back(camera.worldToScreen(point));
  drawScreenPolyline(screen, width, color);
}

void Renderer::drawColoredRuns(const std::vector<Vec2>& points,
                               const std::vector<int>& classes, const Camera& camera,
                               float width, const std::vector<Color>& palette,
                               const Color& fallback) {
  if (points.size() < 2) return;
  const auto colorAt = [&](int value) -> Color {
    if (value < 0 || value >= static_cast<int>(palette.size())) return fallback;
    return palette[static_cast<std::size_t>(value)];
  };
  const auto classAt = [&](std::size_t i) {
    return i < classes.size() ? classes[i] : -1;
  };

  std::size_t runStart = 0;
  int runClass = classAt(0);
  for (std::size_t i = 1; i + 1 < points.size(); ++i) {
    const int current = classAt(i);
    if (current == runClass) continue;
    const std::vector<Vec2> run(points.begin() + runStart, points.begin() + i + 1);
    drawWorldPolyline(run, camera, width, colorAt(runClass));
    runStart = i;
    runClass = current;
  }
  const std::vector<Vec2> run(points.begin() + runStart, points.end());
  drawWorldPolyline(run, camera, width, colorAt(runClass));
}

void Renderer::drawHeadingArrow(Vec2 center, double headingDeg, float length,
                                const Color& color) {
  constexpr double kPi = 3.14159265358979323846;
  const double radians = headingDeg * kPi / 180.0;
  const float dx = static_cast<float>(std::sin(radians));
  const float dy = static_cast<float>(-std::cos(radians));
  const float px = -dy;  // screen-space perpendicular
  const float py = dx;
  const float cx = static_cast<float>(center.x);
  const float cy = static_cast<float>(center.y);
  const float baseX = cx + dx * length * 0.55F;
  const float baseY = cy + dy * length * 0.55F;
  const float halfWidth = length * 0.32F;
  const std::vector<Vertex> vertices = {
      {cx + dx * length, cy + dy * length},
      {baseX + px * halfWidth, baseY + py * halfWidth},
      {baseX - px * halfWidth, baseY - py * halfWidth},
  };
  drawSolid(vertices, color);
}

void Renderer::drawScreenPolyline(const std::vector<Vec2>& points, float width,
                                  const Color& color) {
  if (points.size() < 2) return;
  std::vector<Vertex> vertices;
  vertices.reserve(points.size() * 6 + points.size() * 18);
  const float half = width * 0.5F;

  for (std::size_t i = 0; i + 1 < points.size(); ++i) {
    const Vec2 a = points[i];
    const Vec2 b = points[i + 1];
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double length = std::hypot(dx, dy);
    if (length < 1e-6) continue;
    const double nx = -dy / length * half;
    const double ny = dx / length * half;
    vertices.push_back({static_cast<float>(a.x + nx), static_cast<float>(a.y + ny)});
    vertices.push_back({static_cast<float>(b.x + nx), static_cast<float>(b.y + ny)});
    vertices.push_back({static_cast<float>(b.x - nx), static_cast<float>(b.y - ny)});
    vertices.push_back({static_cast<float>(a.x + nx), static_cast<float>(a.y + ny)});
    vertices.push_back({static_cast<float>(b.x - nx), static_cast<float>(b.y - ny)});
    vertices.push_back({static_cast<float>(a.x - nx), static_cast<float>(a.y - ny)});
  }
  drawSolid(vertices, color);

  if (width > 1.5F) {
    for (std::size_t i = 1; i + 1 < points.size(); ++i) {
      drawCircle(points[i], half, color);
    }
  }
}

void Renderer::drawCircle(Vec2 center, float radius, const Color& color) {
  constexpr int kSegments = 12;
  std::vector<Vertex> vertices;
  vertices.reserve(kSegments * 3);
  for (int i = 0; i < kSegments; ++i) {
    const double a0 = 2.0 * 3.14159265358979323846 * i / kSegments;
    const double a1 = 2.0 * 3.14159265358979323846 * (i + 1) / kSegments;
    vertices.push_back({static_cast<float>(center.x), static_cast<float>(center.y)});
    vertices.push_back({static_cast<float>(center.x + std::cos(a0) * radius),
                        static_cast<float>(center.y + std::sin(a0) * radius)});
    vertices.push_back({static_cast<float>(center.x + std::cos(a1) * radius),
                        static_cast<float>(center.y + std::sin(a1) * radius)});
  }
  drawSolid(vertices, color);
}

void Renderer::drawRect(float x, float y, float width, float height, const Color& color) {
  const std::vector<Vertex> vertices = {
      {x, y}, {x + width, y}, {x + width, y + height},
      {x, y}, {x + width, y + height}, {x, y + height},
  };
  drawSolid(vertices, color);
}

void Renderer::drawSolid(const std::vector<Vertex>& vertices, const Color& color) {
  if (vertices.empty()) return;
  glUseProgram(solidProgram_);
  glUniform2f(solidViewportUniform_, static_cast<float>(width_),
              static_cast<float>(height_));
  glUniform4f(solidColorUniform_, color[0], color[1], color[2], color[3]);
  glBindVertexArray(solidVertexArray_);
  glBindBuffer(GL_ARRAY_BUFFER, solidVertexBuffer_);
  glBufferData(GL_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(vertices.size() * sizeof(Vertex)), vertices.data(),
               GL_DYNAMIC_DRAW);
  glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices.size()));
}

void Renderer::drawTextBlock(const std::string& text, float x, float y, float height,
                             const Color& color) {
  if (!textRenderer_.hasVectorFont()) return;
  float lineY = y;
  std::size_t begin = 0;
  while (begin <= text.size()) {
    const std::size_t end = text.find('\n', begin);
    const std::string line =
        end == std::string::npos ? text.substr(begin) : text.substr(begin, end - begin);
    if (!line.empty()) {
      textRenderer_.drawText(line, x, lineY, height, color, width_, height_);
    }
    if (end == std::string::npos) break;
    lineY += height + 4.0F;
    begin = end + 1;
  }
}

void Renderer::drawPanel(const std::string& text, float rightMargin, float topMargin,
                         float pixelHeight, bool bottomAnchored) {
  if (text.empty() || !textRenderer_.hasVectorFont()) return;
  std::vector<std::string> lines;
  std::size_t begin = 0;
  while (begin <= text.size()) {
    const std::size_t end = text.find('\n', begin);
    lines.push_back(end == std::string::npos ? text.substr(begin)
                                             : text.substr(begin, end - begin));
    if (end == std::string::npos) break;
    begin = end + 1;
  }

  float maxWidth = 0.0F;
  for (const std::string& line : lines) {
    maxWidth = std::max(
        maxWidth, static_cast<float>(textRenderer_.measureText(line, pixelHeight).x));
  }
  const float lineHeight = pixelHeight + 4.0F;
  const float padding = 8.0F;
  const float panelWidth = maxWidth + padding * 2.0F;
  const float panelHeight =
      static_cast<float>(lines.size()) * lineHeight + padding * 2.0F - 4.0F;
  const float x = static_cast<float>(width_) - rightMargin - panelWidth;
  const float y = bottomAnchored
                      ? static_cast<float>(height_) - topMargin - panelHeight
                      : topMargin;
  drawRect(x, y, panelWidth, panelHeight, {0.04F, 0.05F, 0.08F, 0.80F});
  drawTextBlock(text, x + padding, y + padding, pixelHeight,
                {0.82F, 0.88F, 0.96F, 1.0F});
}

void Renderer::drawDeviationTicks(const std::vector<Vec2>& traj,
                                  const std::vector<double>& lateral_dev,
                                  double threshold, const Camera& camera) {
  if (traj.size() < 2 || lateral_dev.empty()) return;

  // Sample every N points to avoid visual clutter.  Adapt N to trajectory
  // length so we get roughly 20-40 ticks regardless of point count.
  const size_t n = traj.size();
  const size_t step = std::max<size_t>(1, n / 30);

  const Color tickColor{1.0F, 0.85F, 0.20F, 0.90F};  // yellow
  const Color overColor{1.0F, 0.30F, 0.30F, 0.95F};  // red for over-threshold
  const float tickHalfLen = 8.0F;  // screen pixels half-length for over-threshold
  const float tickHalfLenSmall = 4.0F;

  for (size_t i = 0; i < n; i += step) {
    if (i >= lateral_dev.size()) break;

    const Vec2& p = traj[i];
    const double dev = lateral_dev[i];
    const bool over = (std::abs(dev) > threshold);

    // Compute local tangent from neighbouring points (screen space).
    size_t prev = (i > 0) ? i - 1 : i;
    size_t next = (i + 1 < n) ? i + 1 : i;
    Vec2 sp = camera.worldToScreen(traj[prev]);
    Vec2 sn = camera.worldToScreen(traj[next]);
    Vec2 sc = camera.worldToScreen(p);
    float dx = sn.x - sp.x;
    float dy = sn.y - sp.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f) continue;
    // Perpendicular (normal) direction in screen space.
    float nx = -dy / len;
    float ny = dx / len;

    // Scale the tick length: base on deviation magnitude, clamped.
    float halfLen = over ? tickHalfLen : tickHalfLenSmall;
    float devScale = std::min(3.0F, static_cast<float>(std::abs(dev) * 10.0F));
    halfLen *= devScale;

    // Draw tick from actual position outward in the direction of deviation.
    // Sign of dev determines which side of the path the vehicle is on.
    float sign = (dev >= 0.0) ? 1.0F : -1.0F;
    Vec2 a = {sc.x + nx * halfLen * sign, sc.y + ny * halfLen * sign};
    Vec2 b = {sc.x - nx * halfLen * sign * 0.3F, sc.y - ny * halfLen * sign * 0.3F};

    std::vector<Vec2> screenLine = {a, b};
    drawScreenPolyline(screenLine, over ? 2.0F : 1.2F, over ? overColor : tickColor);
  }
}

}  // namespace gme::render
