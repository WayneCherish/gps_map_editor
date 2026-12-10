#pragma once

#include "core/document.hpp"

#include <cstddef>
#include <string>
#include <vector>

namespace gme {

struct LaneBoundaries {
  std::vector<GeoPoint> left;
  std::vector<GeoPoint> right;
};

struct ValidationResult {
  bool valid = true;
  std::vector<std::string> errors;
};

void recomputeDerived(Document& document);
double polylineLength(const std::vector<GeoPoint>& points);
std::vector<GeoPoint> removeDuplicatePoints(const std::vector<GeoPoint>& points,
                                            double epsilon = 1e-6);
std::vector<GeoPoint> resampleByArcLength(const std::vector<GeoPoint>& points,
                                          double spacing);
std::vector<GeoPoint> chaikin(const std::vector<GeoPoint>& points, std::size_t iterations = 1);
// Concatenates two routes at their closest endpoints while keeping `first`
// in its current direction (used for stitching tracks into one route).
std::vector<GeoPoint> stitchPolylines(const std::vector<GeoPoint>& first,
                                      const std::vector<GeoPoint>& second);
LaneBoundaries generateBoundaries(const std::vector<GeoPoint>& centerline, double width,
                                  const LocalOrigin& origin = {});
ValidationResult validateDocument(const Document& document);

}  // namespace gme
