#include "camera.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace gme::render {
namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kMinPixelsPerMeter = 1.0e-6;
constexpr double kMaxPixelsPerMeter = 10000.0;

bool finite(Vec2 value) {
  return std::isfinite(value.x) && std::isfinite(value.y);
}
}  // namespace

Vec2 operator+(Vec2 lhs, Vec2 rhs) { return {lhs.x + rhs.x, lhs.y + rhs.y}; }
Vec2 operator-(Vec2 lhs, Vec2 rhs) { return {lhs.x - rhs.x, lhs.y - rhs.y}; }
Vec2 operator*(Vec2 value, double scale) { return {value.x * scale, value.y * scale}; }

Vec2 wgs84ToWebMercator(double latitudeDeg, double longitudeDeg) {
  const double latitude = std::clamp(latitudeDeg, -85.0511287798066, 85.0511287798066);
  const double latitudeRad = latitude * kPi / 180.0;
  return {
      kWebMercatorEarthRadius * longitudeDeg * kPi / 180.0,
      kWebMercatorEarthRadius * std::log(std::tan(kPi / 4.0 + latitudeRad / 2.0))};
}

Camera::Camera(int width, int height) { resize(width, height); }

void Camera::resize(int width, int height) {
  viewportWidth = std::max(1, width);
  viewportHeight = std::max(1, height);
}

Vec2 Camera::screenToWorld(Vec2 screen) const {
  const double safeScale = std::max(pixelsPerMeter, kMinPixelsPerMeter);
  return {center.x + (screen.x - viewportWidth * 0.5) / safeScale,
          center.y - (screen.y - viewportHeight * 0.5) / safeScale};
}

Vec2 Camera::worldToScreen(Vec2 world) const {
  const double safeScale = std::max(pixelsPerMeter, kMinPixelsPerMeter);
  return {viewportWidth * 0.5 + (world.x - center.x) * safeScale,
          viewportHeight * 0.5 - (world.y - center.y) * safeScale};
}

void Camera::setPixelsPerMeter(double value) {
  if (std::isfinite(value) && value > 0.0) {
    pixelsPerMeter = std::clamp(value, kMinPixelsPerMeter, kMaxPixelsPerMeter);
  }
}

void Camera::zoomAt(Vec2 cursorScreen, double wheelSteps) {
  if (!finite(cursorScreen) || !std::isfinite(wheelSteps) || wheelSteps == 0.0) return;
  const Vec2 anchor = screenToWorld(cursorScreen);
  setPixelsPerMeter(pixelsPerMeter * std::exp(0.2 * wheelSteps));
  const Vec2 after = screenToWorld(cursorScreen);
  center = center + (anchor - after);
}

void Camera::panByScreenDelta(Vec2 deltaScreen) {
  if (!finite(deltaScreen)) return;
  const double safeScale = std::max(pixelsPerMeter, kMinPixelsPerMeter);
  center.x -= deltaScreen.x / safeScale;
  center.y += deltaScreen.y / safeScale;
}

void Camera::panByWorldDelta(Vec2 deltaWorld) {
  if (finite(deltaWorld)) center = center + deltaWorld;
}

void Camera::fit(Vec2 minimum, Vec2 maximum, double paddingPixels) {
  if (!finite(minimum) || !finite(maximum)) return;
  if (minimum.x > maximum.x) std::swap(minimum.x, maximum.x);
  if (minimum.y > maximum.y) std::swap(minimum.y, maximum.y);
  center = {(minimum.x + maximum.x) * 0.5, (minimum.y + maximum.y) * 0.5};

  const double padding = std::clamp(paddingPixels, 0.0,
                                    0.45 * std::min(viewportWidth, viewportHeight));
  const double availableWidth = std::max(1.0, viewportWidth - 2.0 * padding);
  const double availableHeight = std::max(1.0, viewportHeight - 2.0 * padding);
  const double spanX = maximum.x - minimum.x;
  const double spanY = maximum.y - minimum.y;
  if (spanX < 1.0e-9 && spanY < 1.0e-9) {
    setPixelsPerMeter(10.0);
    return;
  }
  const double scaleX = spanX > 1.0e-9 ? availableWidth / spanX
                                       : std::numeric_limits<double>::infinity();
  const double scaleY = spanY > 1.0e-9 ? availableHeight / spanY
                                       : std::numeric_limits<double>::infinity();
  setPixelsPerMeter(std::min(scaleX, scaleY));
}

void Camera::fit(const std::vector<Vec2>& points, double paddingPixels) {
  if (points.empty()) return;
  Vec2 minimum{std::numeric_limits<double>::infinity(),
               std::numeric_limits<double>::infinity()};
  Vec2 maximum{-std::numeric_limits<double>::infinity(),
               -std::numeric_limits<double>::infinity()};
  bool any = false;
  for (const Vec2 point : points) {
    if (!finite(point)) continue;
    minimum.x = std::min(minimum.x, point.x);
    minimum.y = std::min(minimum.y, point.y);
    maximum.x = std::max(maximum.x, point.x);
    maximum.y = std::max(maximum.y, point.y);
    any = true;
  }
  if (any) fit(minimum, maximum, paddingPixels);
}

}  // namespace gme::render
