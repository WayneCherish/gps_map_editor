#pragma once

#include <vector>

namespace gme::render {

inline constexpr double kWebMercatorEarthRadius = 6378137.0;
inline constexpr double kWebMercatorOriginShift = 20037508.342789244;
inline constexpr double kWebMercatorWorldSize = 2.0 * kWebMercatorOriginShift;

struct Vec2 {
  double x = 0.0;
  double y = 0.0;
};

Vec2 operator+(Vec2 lhs, Vec2 rhs);
Vec2 operator-(Vec2 lhs, Vec2 rhs);
Vec2 operator*(Vec2 value, double scale);

// Independent of the core geometry module. Latitude is clamped to the OSM range.
Vec2 wgs84ToWebMercator(double latitudeDeg, double longitudeDeg);

class Camera {
 public:
  Vec2 center;
  double pixelsPerMeter = 1.0;
  int viewportWidth = 1;
  int viewportHeight = 1;

  Camera() = default;
  Camera(int width, int height);

  void resize(int width, int height);

  // Screen coordinates are framebuffer pixels with a top-left origin.
  Vec2 screenToWorld(Vec2 screen) const;
  Vec2 worldToScreen(Vec2 world) const;

  void setPixelsPerMeter(double value);
  // Positive wheel steps zoom in while keeping the cursor's world point fixed.
  void zoomAt(Vec2 cursorScreen, double wheelSteps);
  void panByScreenDelta(Vec2 deltaScreen);
  void panByWorldDelta(Vec2 deltaWorld);

  void fit(Vec2 minimum, Vec2 maximum, double paddingPixels = 40.0);
  void fit(const std::vector<Vec2>& points, double paddingPixels = 40.0);
};

}  // namespace gme::render
