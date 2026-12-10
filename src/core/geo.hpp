#pragma once

#include "core/document.hpp"

namespace gme {

struct GeodeticPoint {
  double latitudeDeg = 0.0;
  double longitudeDeg = 0.0;
  double elevation = 0.0;
};

struct EcefPoint {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
};

struct EnuPoint {
  double east = 0.0;
  double north = 0.0;
  double up = 0.0;
};

struct WebMercatorPoint {
  double x = 0.0;
  double y = 0.0;
};

EcefPoint geodeticToEcef(const GeodeticPoint& point);
GeodeticPoint ecefToGeodetic(const EcefPoint& point);

class EnuConverter {
public:
  explicit EnuConverter(const GeodeticPoint& origin);
  explicit EnuConverter(const LocalOrigin& origin);

  EnuPoint toEnu(const GeodeticPoint& point) const;
  GeodeticPoint toGeodetic(const EnuPoint& point) const;
  const GeodeticPoint& origin() const { return origin_; }

private:
  GeodeticPoint origin_;
  EcefPoint originEcef_;
  double sinLatitude_ = 0.0;
  double cosLatitude_ = 1.0;
  double sinLongitude_ = 0.0;
  double cosLongitude_ = 1.0;
};

EnuPoint geodeticToEnu(const GeodeticPoint& point, const LocalOrigin& origin);
GeodeticPoint enuToGeodetic(const EnuPoint& point, const LocalOrigin& origin);

WebMercatorPoint geodeticToWebMercator(const GeodeticPoint& point);
GeodeticPoint webMercatorToGeodetic(const WebMercatorPoint& point);

}  // namespace gme
