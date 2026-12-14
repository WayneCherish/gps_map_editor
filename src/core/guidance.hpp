#pragma once

#include "core/document.hpp"

#include <vector>

namespace gme {

// Tuning constants for the derived per-point guidance values. They are fixed
// defaults on purpose: the exported CSV records enough columns for downstream
// consumers to re-filter, and keeping them constant makes files comparable.
struct GuidanceOptions {
  double lookaheadM = 10.0;              // preview point distance
  double curvatureHalfSpanM = 4.0;       // preferred arc distance to each neighbour
  double curvatureMinSpanM = 3.0;        // below this the 3-point fit is not used
  double curvatureMaxSpanM = 5.0;        // above this the fit is not used
  double maxLateralAccelerationMps2 = 1.0;  // used for the curvature speed limit
};

// Fills one entry per centerline point. `out` is resized to the centerline.
void computeGuidance(const Lane& lane, std::vector<PointGuidance>& out,
                     const GuidanceOptions& options = {});

// Whole-track control frame: origin at the lane start, +x along the heading the
// vehicle faces, +y to the left. Reverse (parking) lanes use the flipped
// heading, so +x always points where the vehicle is heading.
struct ControlFrame {
  double originX = 0.0;
  double originY = 0.0;
  double headingDeg = 0.0;
  bool valid = false;
};

struct FramePoint {
  double x = 0.0;  // forward
  double y = 0.0;  // left
};

ControlFrame makeControlFrame(const Lane& lane);
FramePoint toControlFrame(const ControlFrame& frame, const GeoPoint& point);

}  // namespace gme
