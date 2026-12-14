#include "core/guidance.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace gme {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr std::size_t kNoIndex = std::numeric_limits<std::size_t>::max();

double normalizeDegrees(double degrees) {
  double value = std::fmod(degrees, 360.0);
  if (value < 0.0) value += 360.0;
  // Fold values that rounded up to 360 back to 0 so a due-north heading is
  // reported as 0 rather than 360 (projection noise can leave ~1e-7 deg).
  if (value >= 360.0 - 1e-6) value = 0.0;
  return value;
}

// Degrees clockwise from north (x east, y north), matching the rest of the
// editor and the `azimuth_deg` column.
double bearingDegrees(double dx, double dy) {
  if (std::abs(dx) < 1e-15 && std::abs(dy) < 1e-15) return 0.0;
  return normalizeDegrees(std::atan2(dx, dy) * 180.0 / kPi);
}

std::vector<double> cumulativeLengths(const std::vector<GeoPoint>& points) {
  std::vector<double> result(points.size(), 0.0);
  for (std::size_t i = 1; i < points.size(); ++i) {
    result[i] = result[i - 1] + std::hypot(points[i].x - points[i - 1].x,
                                           points[i].y - points[i - 1].y);
  }
  return result;
}

GeoPoint interpolate(const GeoPoint& a, const GeoPoint& b, double ratio) {
  GeoPoint result;
  result.x = a.x + ratio * (b.x - a.x);
  result.y = a.y + ratio * (b.y - a.y);
  result.latitudeDeg = a.latitudeDeg + ratio * (b.latitudeDeg - a.latitudeDeg);
  result.longitudeDeg = a.longitudeDeg + ratio * (b.longitudeDeg - a.longitudeDeg);
  result.azimuthDeg = bearingDegrees(b.x - a.x, b.y - a.y);
  if (a.elevation && b.elevation) {
    result.elevation = *a.elevation + ratio * (*b.elevation - *a.elevation);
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
  const double span = cumulative[right] - cumulative[left];
  if (span <= 0.0) return points[right];
  return interpolate(points[left], points[right], (distance - cumulative[left]) / span);
}

// Picks the neighbour used by the 3-point curvature fit.
//
// Normal tracks: the neighbour whose arc distance from `index` is closest to
// the target span inside [min, max]. Tracks shorter than two minimum spans are
// resampled too coarsely for that window, so they fall back to the farthest
// reachable neighbour (this keeps short parking stubs usable).
std::size_t findNeighbour(const std::vector<double>& cumulative, std::size_t index,
                          bool forwardDirection, const GuidanceOptions& options,
                          bool relaxed, double& span) {
  const double target = std::max(1e-3, options.curvatureHalfSpanM);
  // Accept neighbours within +-25% of the requested span (4 m -> 3..5 m).
  const double minimum = target * 0.75;
  const double maximum = target * 1.25;
  const double base = cumulative[index];

  std::size_t best = kNoIndex;
  double bestScore = std::numeric_limits<double>::infinity();
  for (std::size_t step = 1;; ++step) {
    if (forwardDirection) {
      if (index + step >= cumulative.size()) break;
    } else {
      if (step > index) break;
    }
    const std::size_t candidate = forwardDirection ? index + step : index - step;
    const double distance =
        forwardDirection ? cumulative[candidate] - base : base - cumulative[candidate];
    if (distance > maximum) break;
    const double score = relaxed ? -distance : std::abs(distance - target);
    if (score < bestScore) {
      bestScore = score;
      best = candidate;
      span = distance;
    }
  }
  // A too-short span still fits a circle, but the noise is unacceptable, so
  // normal tracks only accept neighbours inside the configured window.
  if (!relaxed && best != kNoIndex && span < minimum) return kNoIndex;
  return best;
}

}  // namespace

void computeGuidance(const Lane& lane, std::vector<PointGuidance>& out,
                     const GuidanceOptions& options) {
  const std::vector<GeoPoint>& points = lane.centerline;
  // Speed limits edited by the operator are inputs, not derived values: keep
  // them when the guidance of an unchanged track is recomputed.
  const std::vector<PointGuidance> previous =
      out.size() == points.size() ? out : std::vector<PointGuidance>{};
  out.assign(points.size(), PointGuidance{});
  if (points.empty()) return;

  const bool reverse = lane.direction == LaneDirection::Backward;
  const std::vector<double> cumulative = cumulativeLengths(points);
  const double totalLength = cumulative.back();
  // Tracks shorter than two minimum spans cannot satisfy the normal window.
  const double minimumSpan = std::max(1e-3, options.curvatureHalfSpanM) * 0.75;
  const bool relaxed = totalLength < 2.0 * minimumSpan;
  const double lookahead = std::max(0.0, options.lookaheadM);

  for (std::size_t i = 0; i < points.size(); ++i) {
    PointGuidance& guidance = out[i];
    guidance.reverse = reverse;
    guidance.role = points.size() == 1
                        ? PointRole::Start
                        : (i == 0 ? PointRole::Start
                                  : (i + 1 == points.size() ? PointRole::End
                                                            : PointRole::Middle));

    // Heading: smoothed path tangent (central difference), flipped on reverse
    // lanes so it always describes how the vehicle is pointing.
    double tangentDx = 0.0;
    double tangentDy = 0.0;
    if (points.size() >= 2) {
      if (i == 0) {
        tangentDx = points[1].x - points[0].x;
        tangentDy = points[1].y - points[0].y;
      } else if (i + 1 == points.size()) {
        tangentDx = points[i].x - points[i - 1].x;
        tangentDy = points[i].y - points[i - 1].y;
      } else {
        tangentDx = points[i + 1].x - points[i - 1].x;
        tangentDy = points[i + 1].y - points[i - 1].y;
      }
    }
    guidance.headingDeg =
        normalizeDegrees(bearingDegrees(tangentDx, tangentDy) + (reverse ? 180.0 : 0.0));

    if (i + 1 < points.size()) {
      guidance.hasNextHeading = true;
      guidance.nextHeadingDeg =
          bearingDegrees(points[i + 1].x - points[i].x, points[i + 1].y - points[i].y);
    }

    // Preview point on the polyline; clamped at the track end and reported with
    // the actual remaining distance.
    if (i + 1 < points.size()) {
      const double target = std::min(cumulative[i] + lookahead, totalLength);
      guidance.lookahead = pointAtDistance(points, cumulative, target);
      guidance.lookaheadDistanceM = target - cumulative[i];
      guidance.hasLookahead = guidance.lookaheadDistanceM >= 0.5;
      if (guidance.hasLookahead) {
        guidance.lookaheadHeadingDeg =
            bearingDegrees(guidance.lookahead.x - points[i].x,
                           guidance.lookahead.y - points[i].y);
      }
    }

    // Operator-supplied speed limits survive the recompute; the cap falls back
    // to the lane limit when the point has no override.
    if (!previous.empty()) {
      guidance.hasSourceLimit = previous[i].hasSourceLimit;
      guidance.sourceLimitKph = previous[i].sourceLimitKph;
      guidance.hasMaxOverride = previous[i].hasMaxOverride;
      guidance.maxSpeedKph = previous[i].maxSpeedKph;
    }
    if (!guidance.hasMaxOverride) guidance.maxSpeedKph = lane.speedLimitKph;

    // 3-point curvature.
    if (points.size() >= 3 && i > 0 && i + 1 < points.size()) {
      double backwardSpan = 0.0;
      double forwardSpan = 0.0;
      const std::size_t before =
          findNeighbour(cumulative, i, false, options, relaxed, backwardSpan);
      const std::size_t after =
          findNeighbour(cumulative, i, true, options, relaxed, forwardSpan);
      if (before != kNoIndex && after != kNoIndex && backwardSpan > 1e-6 &&
          forwardSpan > 1e-6) {
        const GeoPoint& a = points[before];
        const GeoPoint& b = points[i];
        const GeoPoint& c = points[after];
        const double ux = b.x - a.x;
        const double uy = b.y - a.y;
        const double vx = c.x - b.x;
        const double vy = c.y - b.y;
        const double wx = c.x - a.x;
        const double wy = c.y - a.y;
        const double denominator =
            std::hypot(ux, uy) * std::hypot(vx, vy) * std::hypot(wx, wy);
        if (denominator > 1e-9) {
          const double cross = ux * vy - uy * vx;  // > 0 when turning left
          guidance.curvatureValid = true;
          guidance.curvature1pm = 2.0 * cross / denominator;
          guidance.curvatureSpanM = std::min(backwardSpan, forwardSpan);
        }
      }
    }

    if (guidance.curvatureValid) {
      const double absoluteCurvature = std::abs(guidance.curvature1pm);
      // A radius beyond ~100 km is treated as straight: no curvature-based
      // restriction, so the column stays empty instead of printing a huge number.
      if (absoluteCurvature > 1e-5) {
        const double radius = 1.0 / absoluteCurvature;
        const double speedMps =
            std::sqrt(std::max(0.0, options.maxLateralAccelerationMps2) * radius);
        guidance.hasCurvatureSpeed = true;
        guidance.curvatureSpeedKph = speedMps * 3.6;
      }
    }

    // Effective limit: the tightest of the operator limit, the curvature limit
    // and the point cap. The cap always exists, so the result is never empty.
    guidance.speedLimitKph = guidance.maxSpeedKph;
    if (guidance.hasCurvatureSpeed) {
      guidance.speedLimitKph = std::min(guidance.speedLimitKph, guidance.curvatureSpeedKph);
    }
    if (guidance.hasSourceLimit) {
      guidance.speedLimitKph = std::min(guidance.speedLimitKph, guidance.sourceLimitKph);
    }
  }
}

ControlFrame makeControlFrame(const Lane& lane) {
  ControlFrame frame;
  const std::vector<GeoPoint>& points = lane.centerline;
  if (points.empty()) return frame;

  frame.originX = points.front().x;
  frame.originY = points.front().y;
  const bool reverse = lane.direction == LaneDirection::Backward;
  if (points.size() == 1) {
    frame.headingDeg = reverse ? 180.0 : 0.0;
  } else {
    frame.headingDeg = normalizeDegrees(
        bearingDegrees(points[1].x - points[0].x, points[1].y - points[0].y) +
        (reverse ? 180.0 : 0.0));
  }
  frame.valid = true;
  return frame;
}

FramePoint toControlFrame(const ControlFrame& frame, const GeoPoint& point) {
  FramePoint result;
  if (!frame.valid) return result;
  const double heading = frame.headingDeg * kPi / 180.0;
  const double dx = point.x - frame.originX;
  const double dy = point.y - frame.originY;
  result.x = dx * std::sin(heading) + dy * std::cos(heading);
  result.y = -dx * std::cos(heading) + dy * std::sin(heading);
  return result;
}

}  // namespace gme
