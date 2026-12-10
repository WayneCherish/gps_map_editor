#include "core/geo.hpp"

#include <algorithm>
#include <cmath>

namespace gme {
namespace {

constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kSemiMajorAxis = 6378137.0;
constexpr double kFlattening = 1.0 / 298.257223563;
constexpr double kEccentricitySquared = kFlattening * (2.0 - kFlattening);
constexpr double kSemiMinorAxis = kSemiMajorAxis * (1.0 - kFlattening);
constexpr double kSecondEccentricitySquared =
    (kSemiMajorAxis * kSemiMajorAxis - kSemiMinorAxis * kSemiMinorAxis) /
    (kSemiMinorAxis * kSemiMinorAxis);
constexpr double kMaxWebMercatorLatitude = 85.0511287798066;

double toRadians(double degrees) { return degrees * kPi / 180.0; }
double toDegrees(double radians) { return radians * 180.0 / kPi; }

}  // namespace

EcefPoint geodeticToEcef(const GeodeticPoint& point) {
  const double latitude = toRadians(point.latitudeDeg);
  const double longitude = toRadians(point.longitudeDeg);
  const double sinLatitude = std::sin(latitude);
  const double cosLatitude = std::cos(latitude);
  const double primeVerticalRadius =
      kSemiMajorAxis / std::sqrt(1.0 - kEccentricitySquared * sinLatitude * sinLatitude);

  return {
      (primeVerticalRadius + point.elevation) * cosLatitude * std::cos(longitude),
      (primeVerticalRadius + point.elevation) * cosLatitude * std::sin(longitude),
      (primeVerticalRadius * (1.0 - kEccentricitySquared) + point.elevation) * sinLatitude,
  };
}

GeodeticPoint ecefToGeodetic(const EcefPoint& point) {
  const double horizontal = std::hypot(point.x, point.y);
  if (horizontal < 1e-9) {
    const double latitude = point.z < 0.0 ? -kPi / 2.0 : kPi / 2.0;
    return {toDegrees(latitude), 0.0, std::abs(point.z) - kSemiMinorAxis};
  }

  const double longitude = std::atan2(point.y, point.x);
  const double reducedLatitude =
      std::atan2(point.z * kSemiMajorAxis, horizontal * kSemiMinorAxis);
  const double sinReduced = std::sin(reducedLatitude);
  const double cosReduced = std::cos(reducedLatitude);
  const double latitude = std::atan2(
      point.z + kSecondEccentricitySquared * kSemiMinorAxis * sinReduced * sinReduced * sinReduced,
      horizontal - kEccentricitySquared * kSemiMajorAxis * cosReduced * cosReduced * cosReduced);
  const double sinLatitude = std::sin(latitude);
  const double primeVerticalRadius =
      kSemiMajorAxis / std::sqrt(1.0 - kEccentricitySquared * sinLatitude * sinLatitude);
  const double elevation = horizontal / std::cos(latitude) - primeVerticalRadius;
  return {toDegrees(latitude), toDegrees(longitude), elevation};
}

EnuConverter::EnuConverter(const GeodeticPoint& origin)
    : origin_(origin), originEcef_(geodeticToEcef(origin)) {
  const double latitude = toRadians(origin.latitudeDeg);
  const double longitude = toRadians(origin.longitudeDeg);
  sinLatitude_ = std::sin(latitude);
  cosLatitude_ = std::cos(latitude);
  sinLongitude_ = std::sin(longitude);
  cosLongitude_ = std::cos(longitude);
}

EnuConverter::EnuConverter(const LocalOrigin& origin)
    : EnuConverter(GeodeticPoint{origin.latitudeDeg, origin.longitudeDeg, origin.elevation}) {}

EnuPoint EnuConverter::toEnu(const GeodeticPoint& point) const {
  const EcefPoint ecef = geodeticToEcef(point);
  const double dx = ecef.x - originEcef_.x;
  const double dy = ecef.y - originEcef_.y;
  const double dz = ecef.z - originEcef_.z;
  return {
      -sinLongitude_ * dx + cosLongitude_ * dy,
      -sinLatitude_ * cosLongitude_ * dx - sinLatitude_ * sinLongitude_ * dy +
          cosLatitude_ * dz,
      cosLatitude_ * cosLongitude_ * dx + cosLatitude_ * sinLongitude_ * dy + sinLatitude_ * dz,
  };
}

GeodeticPoint EnuConverter::toGeodetic(const EnuPoint& point) const {
  const EcefPoint ecef{
      originEcef_.x - sinLongitude_ * point.east - sinLatitude_ * cosLongitude_ * point.north +
          cosLatitude_ * cosLongitude_ * point.up,
      originEcef_.y + cosLongitude_ * point.east - sinLatitude_ * sinLongitude_ * point.north +
          cosLatitude_ * sinLongitude_ * point.up,
      originEcef_.z + cosLatitude_ * point.north + sinLatitude_ * point.up,
  };
  return ecefToGeodetic(ecef);
}

EnuPoint geodeticToEnu(const GeodeticPoint& point, const LocalOrigin& origin) {
  return EnuConverter(origin).toEnu(point);
}

GeodeticPoint enuToGeodetic(const EnuPoint& point, const LocalOrigin& origin) {
  return EnuConverter(origin).toGeodetic(point);
}

WebMercatorPoint geodeticToWebMercator(const GeodeticPoint& point) {
  const double latitude = std::clamp(point.latitudeDeg, -kMaxWebMercatorLatitude,
                                     kMaxWebMercatorLatitude);
  return {
      kSemiMajorAxis * toRadians(point.longitudeDeg),
      kSemiMajorAxis * std::log(std::tan(kPi / 4.0 + toRadians(latitude) / 2.0)),
  };
}

GeodeticPoint webMercatorToGeodetic(const WebMercatorPoint& point) {
  return {
      toDegrees(2.0 * std::atan(std::exp(point.y / kSemiMajorAxis)) - kPi / 2.0),
      toDegrees(point.x / kSemiMajorAxis),
      0.0,
  };
}

}  // namespace gme
