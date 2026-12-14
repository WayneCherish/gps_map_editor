#include "core/geometry.hpp"

#include "core/geo.hpp"
#include "core/guidance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace gme {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;

double azimuthDegrees(double dx, double dy) {
  if (std::abs(dx) < 1e-15 && std::abs(dy) < 1e-15) return 0.0;
  double azimuth = std::atan2(dx, dy) * 180.0 / kPi;
  azimuth = std::fmod(azimuth + 360.0, 360.0);
  if (azimuth >= 360.0 - 1e-6) azimuth = 0.0;
  return azimuth;
}

void recomputePoints(std::vector<GeoPoint>& points, const EnuConverter& converter) {
  for (auto& point : points) {
    const EnuPoint enu = converter.toEnu(
        {point.latitudeDeg, point.longitudeDeg, point.elevation.value_or(converter.origin().elevation)});
    point.x = enu.east;
    point.y = enu.north;
  }

  if (points.size() == 1) {
    points.front().azimuthDeg = 0.0;
    return;
  }
  for (std::size_t i = 0; i < points.size(); ++i) {
    if (i == 0) {
      points[i].azimuthDeg = azimuthDegrees(points[1].x - points[0].x, points[1].y - points[0].y);
    } else if (i + 1 == points.size()) {
      points[i].azimuthDeg =
          azimuthDegrees(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
    } else {
      points[i].azimuthDeg =
          azimuthDegrees(points[i + 1].x - points[i - 1].x, points[i + 1].y - points[i - 1].y);
    }
  }
}

GeoPoint interpolate(const GeoPoint& a, const GeoPoint& b, double ratio) {
  GeoPoint result;
  result.latitudeDeg = a.latitudeDeg + ratio * (b.latitudeDeg - a.latitudeDeg);
  result.longitudeDeg = a.longitudeDeg + ratio * (b.longitudeDeg - a.longitudeDeg);
  result.x = a.x + ratio * (b.x - a.x);
  result.y = a.y + ratio * (b.y - a.y);
  result.azimuthDeg = azimuthDegrees(b.x - a.x, b.y - a.y);
  if (a.elevation && b.elevation) {
    result.elevation = *a.elevation + ratio * (*b.elevation - *a.elevation);
  }
  return result;
}

std::vector<double> cumulativeLengths(const std::vector<GeoPoint>& points) {
  std::vector<double> result(points.size(), 0.0);
  for (std::size_t i = 1; i < points.size(); ++i) {
    result[i] = result[i - 1] + std::hypot(points[i].x - points[i - 1].x,
                                           points[i].y - points[i - 1].y);
  }
  return result;
}

GeoPoint pointAtDistance(const std::vector<GeoPoint>& points,
                         const std::vector<double>& cumulative, double distance) {
  if (distance <= 0.0) return points.front();
  if (distance >= cumulative.back()) return points.back();
  const auto upper = std::upper_bound(cumulative.begin(), cumulative.end(), distance);
  const std::size_t right = static_cast<std::size_t>(upper - cumulative.begin());
  const std::size_t left = right - 1;
  const double segmentLength = cumulative[right] - cumulative[left];
  if (segmentLength <= 0.0) return points[right];
  return interpolate(points[left], points[right], (distance - cumulative[left]) / segmentLength);
}

void validatePoints(const std::vector<GeoPoint>& points, const std::string& name,
                    ValidationResult& result) {
  for (std::size_t i = 0; i < points.size(); ++i) {
    const auto& point = points[i];
    const std::string prefix = name + "[" + std::to_string(i) + "]: ";
    if (!std::isfinite(point.latitudeDeg) || point.latitudeDeg < -90.0 ||
        point.latitudeDeg > 90.0) {
      result.errors.push_back(prefix + "latitude is outside [-90, 90]");
    }
    if (!std::isfinite(point.longitudeDeg) || point.longitudeDeg < -180.0 ||
        point.longitudeDeg > 180.0) {
      result.errors.push_back(prefix + "longitude is outside [-180, 180]");
    }
    if (!std::isfinite(point.x) || !std::isfinite(point.y) ||
        !std::isfinite(point.azimuthDeg)) {
      result.errors.push_back(prefix + "derived coordinates are not finite");
    }
    if (point.elevation && !std::isfinite(*point.elevation)) {
      result.errors.push_back(prefix + "elevation is not finite");
    }
  }
}

}  // namespace

void recomputeDerived(Document& document) {
  if (!document.origin.valid) {
    const GeoPoint* first = nullptr;
    for (const Lane& route : document.routes) {
      if (!route.centerline.empty()) {
        first = &route.centerline.front();
        break;
      }
    }
    if (first) {
      document.origin.latitudeDeg = first->latitudeDeg;
      document.origin.longitudeDeg = first->longitudeDeg;
      document.origin.elevation = first->elevation.value_or(0.0);
      document.origin.valid = true;
    }
  }
  if (!document.origin.valid) return;

  const EnuConverter converter(document.origin);
  for (Lane& route : document.routes) {
    recomputePoints(route.centerline, converter);
    computeGuidance(route, route.guidance, document.guidanceOptions);
  }
}

double polylineLength(const std::vector<GeoPoint>& points) {
  double length = 0.0;
  for (std::size_t i = 1; i < points.size(); ++i) {
    length += std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
  }
  return length;
}

std::vector<GeoPoint> removeDuplicatePoints(const std::vector<GeoPoint>& points, double epsilon) {
  if (epsilon < 0.0 || !std::isfinite(epsilon)) {
    throw std::invalid_argument("duplicate-point epsilon must be finite and non-negative");
  }
  std::vector<GeoPoint> result;
  result.reserve(points.size());
  const double epsilonSquared = epsilon * epsilon;
  for (const auto& point : points) {
    if (result.empty()) {
      result.push_back(point);
      continue;
    }
    const double dx = point.x - result.back().x;
    const double dy = point.y - result.back().y;
    if (dx * dx + dy * dy > epsilonSquared) result.push_back(point);
  }
  return result;
}

std::vector<GeoPoint> resampleByArcLength(const std::vector<GeoPoint>& points, double spacing) {
  if (!(spacing > 0.0) || !std::isfinite(spacing)) {
    throw std::invalid_argument("resampling spacing must be finite and positive");
  }
  const auto cleaned = removeDuplicatePoints(points);
  if (cleaned.size() < 2) return cleaned;

  const auto cumulative = cumulativeLengths(cleaned);
  const double length = cumulative.back();
  if (length <= 0.0) return {cleaned.front()};

  std::vector<double> targets{0.0};
  for (std::size_t i = 1;; ++i) {
    const double distance = static_cast<double>(i) * spacing;
    if (!(distance < length - 1e-9)) break;
    targets.push_back(distance);
  }
  targets.push_back(length);

  std::vector<GeoPoint> result;
  result.reserve(targets.size());
  for (const double distance : targets) {
    result.push_back(pointAtDistance(cleaned, cumulative, distance));
  }
  result.front() = cleaned.front();
  result.back() = cleaned.back();
  return result;
}

std::vector<GeoPoint> chaikin(const std::vector<GeoPoint>& points, std::size_t iterations) {
  std::vector<GeoPoint> result = points;
  if (result.size() < 3) return result;

  for (std::size_t iteration = 0; iteration < iterations; ++iteration) {
    std::vector<GeoPoint> smoothed;
    smoothed.reserve(result.size() * 2);
    smoothed.push_back(result.front());
    for (std::size_t i = 0; i + 1 < result.size(); ++i) {
      smoothed.push_back(interpolate(result[i], result[i + 1], 0.25));
      smoothed.push_back(interpolate(result[i], result[i + 1], 0.75));
    }
    smoothed.push_back(result.back());
    result = std::move(smoothed);
  }
  return result;
}

std::vector<GeoPoint> stitchPolylines(const std::vector<GeoPoint>& first,
                                      const std::vector<GeoPoint>& second) {
  if (first.empty()) return second;
  if (second.empty()) return first;

  std::vector<GeoPoint> reversed = second;
  std::reverse(reversed.begin(), reversed.end());

  const auto gap = [](const GeoPoint& a, const GeoPoint& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
  };
  const auto join = [](const std::vector<GeoPoint>& a, const std::vector<GeoPoint>& b) {
    std::vector<GeoPoint> result = a;
    if (!result.empty() && !b.empty()) {
      const double distance =
          std::hypot(result.back().x - b.front().x, result.back().y - b.front().y);
      result.insert(result.end(), distance < 1e-9 ? b.begin() + 1 : b.begin(), b.end());
    } else {
      result.insert(result.end(), b.begin(), b.end());
    }
    return result;
  };

  struct Candidate {
    std::vector<GeoPoint> points;
    double gap = 0.0;
  };
  std::vector<Candidate> candidates;
  candidates.push_back({join(first, second), gap(first.back(), second.front())});
  candidates.push_back({join(first, reversed), gap(first.back(), reversed.front())});
  candidates.push_back({join(second, first), gap(second.back(), first.front())});
  candidates.push_back({join(reversed, first), gap(reversed.back(), first.front())});

  const Candidate* best = &candidates.front();
  for (const Candidate& candidate : candidates) {
    if (candidate.gap < best->gap) best = &candidate;
  }
  return best->points;
}

LaneBoundaries generateBoundaries(const std::vector<GeoPoint>& centerline, double width,
                                  const LocalOrigin& origin) {
  if (!(width >= 0.0) || !std::isfinite(width)) {
    throw std::invalid_argument("lane width must be finite and non-negative");
  }
  LaneBoundaries boundaries;
  if (centerline.empty()) return boundaries;
  boundaries.left.reserve(centerline.size());
  boundaries.right.reserve(centerline.size());
  const double halfWidth = width / 2.0;

  for (std::size_t i = 0; i < centerline.size(); ++i) {
    double tx = 0.0;
    double ty = 0.0;
    if (centerline.size() == 1) {
      const double azimuth = centerline[i].azimuthDeg * kPi / 180.0;
      tx = std::sin(azimuth);
      ty = std::cos(azimuth);
    } else if (i == 0) {
      tx = centerline[1].x - centerline[0].x;
      ty = centerline[1].y - centerline[0].y;
    } else if (i + 1 == centerline.size()) {
      tx = centerline[i].x - centerline[i - 1].x;
      ty = centerline[i].y - centerline[i - 1].y;
    } else {
      tx = centerline[i + 1].x - centerline[i - 1].x;
      ty = centerline[i + 1].y - centerline[i - 1].y;
    }
    const double norm = std::hypot(tx, ty);
    if (norm > 1e-12) {
      tx /= norm;
      ty /= norm;
    } else {
      tx = 0.0;
      ty = 1.0;
    }

    GeoPoint left;
    GeoPoint right;
    left.x = centerline[i].x - ty * halfWidth;
    left.y = centerline[i].y + tx * halfWidth;
    right.x = centerline[i].x + ty * halfWidth;
    right.y = centerline[i].y - tx * halfWidth;
    left.elevation = centerline[i].elevation;
    right.elevation = centerline[i].elevation;
    if (origin.valid) {
      const EnuConverter converter(origin);
      const auto leftGeo = converter.toGeodetic(
          {left.x, left.y, centerline[i].elevation.value_or(origin.elevation) - origin.elevation});
      const auto rightGeo = converter.toGeodetic(
          {right.x, right.y, centerline[i].elevation.value_or(origin.elevation) - origin.elevation});
      left.latitudeDeg = leftGeo.latitudeDeg;
      left.longitudeDeg = leftGeo.longitudeDeg;
      left.elevation = leftGeo.elevation;
      right.latitudeDeg = rightGeo.latitudeDeg;
      right.longitudeDeg = rightGeo.longitudeDeg;
      right.elevation = rightGeo.elevation;
    }
    boundaries.left.push_back(left);
    boundaries.right.push_back(right);
  }
  return boundaries;
}

ValidationResult validateDocument(const Document& document) {
  ValidationResult result;
  if (document.schemaVersion < 1 || document.schemaVersion > 2) {
    result.errors.push_back("unsupported schema version");
  }
  if (document.origin.valid) {
    if (!std::isfinite(document.origin.latitudeDeg) || document.origin.latitudeDeg < -90.0 ||
        document.origin.latitudeDeg > 90.0 || !std::isfinite(document.origin.longitudeDeg) ||
        document.origin.longitudeDeg < -180.0 || document.origin.longitudeDeg > 180.0 ||
        !std::isfinite(document.origin.elevation)) {
      result.errors.push_back("origin is invalid");
    }
  }
  if (document.routes.empty()) {
    result.errors.push_back("document has no routes");
  }
  if (document.activeRoute < 0 ||
      document.activeRoute >= static_cast<int>(document.routes.size())) {
    result.errors.push_back("active route index is out of range");
  }
  for (std::size_t i = 0; i < document.routes.size(); ++i) {
    const Lane& lane = document.routes[i];
    const std::string prefix = "route " + std::to_string(i + 1) + ": ";
    if (lane.centerline.size() < 2) {
      result.errors.push_back(prefix + "centerline must contain at least two points");
    }
    if (!(lane.width > 0.0) || !std::isfinite(lane.width)) {
      result.errors.push_back(prefix + "width must be finite and positive");
    }
    if (lane.speedLimitKph < 0.0 || !std::isfinite(lane.speedLimitKph)) {
      result.errors.push_back(prefix + "speed limit must be finite and non-negative");
    }
    validatePoints(lane.centerline, prefix + "centerline", result);
  }
  result.valid = result.errors.empty();
  return result;
}

}  // namespace gme
