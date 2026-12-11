#pragma once

#include "core/document.hpp"

#include <vector>

namespace gme {

// Two-point (or N-point least-squares) similarity transform in the Web
// Mercator metre plane, used to fit a fictitious track onto the real tile map.
struct Similarity {
  double scale = 1.0;
  double rotationRad = 0.0;
  // Translation applied after scale/rotation, in Web Mercator metres.
  double translationX = 0.0;
  double translationY = 0.0;
  // Root-mean-square anchor error in metres (exactly 0 for two anchors).
  double residualM = 0.0;
  bool valid = false;
  std::string error;
};

// Solves P' = scale * R(rotation) * P + translation from anchor pairs.
// `track` is the fictitious coordinate, `map` the real map coordinate.
Similarity solveSimilarity(const std::vector<AlignAnchor>& anchors);

// Applies the solved transform to one point in place, keeping elevation and
// the custom attributes untouched.
void applySimilarity(const Similarity& transform, GeoPoint& point);

std::vector<GeoPoint> applySimilarity(const Similarity& transform,
                                      const std::vector<GeoPoint>& points);

}  // namespace gme
