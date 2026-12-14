#pragma once

#include "core/document.hpp"

#include <vector>

namespace gme {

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
