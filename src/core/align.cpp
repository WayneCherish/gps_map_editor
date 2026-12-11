#include "core/align.hpp"

#include "core/geo.hpp"

#include <cmath>
#include <cstddef>

namespace gme {
namespace {

constexpr double kMinimumAnchorSpreadSquared = 0.25;  // 0.5 m between anchors
constexpr double kMinimumScale = 0.01;
constexpr double kMaximumScale = 100.0;

WebMercatorPoint mercator(const GeoPoint& point) {
  return geodeticToWebMercator({point.latitudeDeg, point.longitudeDeg, 0.0});
}

}  // namespace

Similarity solveSimilarity(const std::vector<AlignAnchor>& anchors) {
  Similarity result;
  if (anchors.size() < 2) {
    result.error = "need at least two anchor pairs";
    return result;
  }

  const std::size_t count = anchors.size();
  std::vector<WebMercatorPoint> track;
  std::vector<WebMercatorPoint> map;
  track.reserve(count);
  map.reserve(count);
  double trackCenterX = 0.0;
  double trackCenterY = 0.0;
  double mapCenterX = 0.0;
  double mapCenterY = 0.0;
  for (const AlignAnchor& anchor : anchors) {
    if (!std::isfinite(anchor.track.latitudeDeg) ||
        !std::isfinite(anchor.track.longitudeDeg) ||
        !std::isfinite(anchor.map.latitudeDeg) ||
        !std::isfinite(anchor.map.longitudeDeg)) {
      result.error = "anchor coordinates are not finite";
      return result;
    }
    const WebMercatorPoint a = mercator(anchor.track);
    const WebMercatorPoint b = mercator(anchor.map);
    track.push_back(a);
    map.push_back(b);
    trackCenterX += a.x;
    trackCenterY += a.y;
    mapCenterX += b.x;
    mapCenterY += b.y;
  }
  trackCenterX /= static_cast<double>(count);
  trackCenterY /= static_cast<double>(count);
  mapCenterX /= static_cast<double>(count);
  mapCenterY /= static_cast<double>(count);

  double trackSpread = 0.0;
  double mapSpread = 0.0;
  double dot = 0.0;
  double cross = 0.0;
  for (std::size_t i = 0; i < count; ++i) {
    const double ax = track[i].x - trackCenterX;
    const double ay = track[i].y - trackCenterY;
    const double bx = map[i].x - mapCenterX;
    const double by = map[i].y - mapCenterY;
    trackSpread += ax * ax + ay * ay;
    mapSpread += bx * bx + by * by;
    dot += ax * bx + ay * by;
    cross += ax * by - ay * bx;
  }

  if (trackSpread < kMinimumAnchorSpreadSquared) {
    result.error = "track anchors are too close together";
    return result;
  }
  const double scale = std::sqrt(mapSpread / trackSpread);
  if (!std::isfinite(scale) || scale < kMinimumScale || scale > kMaximumScale) {
    result.error = "scale out of range";
    return result;
  }

  const double rotation = std::atan2(cross, dot);
  const double cosine = std::cos(rotation);
  const double sine = std::sin(rotation);
  result.scale = scale;
  result.rotationRad = rotation;
  result.translationX =
      mapCenterX - scale * (cosine * trackCenterX - sine * trackCenterY);
  result.translationY =
      mapCenterY - scale * (sine * trackCenterX + cosine * trackCenterY);

  double squaredError = 0.0;
  for (std::size_t i = 0; i < count; ++i) {
    const double x = scale * (cosine * track[i].x - sine * track[i].y) +
                     result.translationX;
    const double y = scale * (sine * track[i].x + cosine * track[i].y) +
                     result.translationY;
    squaredError += (x - map[i].x) * (x - map[i].x) +
                    (y - map[i].y) * (y - map[i].y);
  }
  result.residualM = std::sqrt(squaredError / static_cast<double>(count));
  result.valid = true;
  return result;
}

void applySimilarity(const Similarity& transform, GeoPoint& point) {
  const WebMercatorPoint source = mercator(point);
  const double cosine = std::cos(transform.rotationRad);
  const double sine = std::sin(transform.rotationRad);
  const WebMercatorPoint target{
      transform.scale * (cosine * source.x - sine * source.y) + transform.translationX,
      transform.scale * (sine * source.x + cosine * source.y) + transform.translationY,
  };
  const GeodeticPoint geodetic = webMercatorToGeodetic(target);
  point.latitudeDeg = geodetic.latitudeDeg;
  point.longitudeDeg = geodetic.longitudeDeg;
}

std::vector<GeoPoint> applySimilarity(const Similarity& transform,
                                      const std::vector<GeoPoint>& points) {
  std::vector<GeoPoint> result = points;
  for (GeoPoint& point : result) applySimilarity(transform, point);
  return result;
}

}  // namespace gme
