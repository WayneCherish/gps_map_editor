#pragma once

#include "core/document.hpp"

#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace gme {

// A single vehicle state snapshot received from the lower computer.
struct HilVehicleState {
  int64_t timestamp_us = 0;
  double x = 0.0;
  double y = 0.0;
  double theta = 0.0;  // heading (rad)
  double v = 0.0;      // velocity (m/s)
  double delta = 0.0;  // steering angle (rad)
  double gear = 0.0;   // 0=neutral, 1=forward, -1=reverse
  double beta = 0.0;   // sideslip angle (rad)
};

// Consistency metrics computed from reference vs actual trajectories.
struct ConsistencyMetrics {
  uint32_t point_count = 0;
  double lateral_rms = 0.0;
  double lateral_max = 0.0;
  double heading_rms_rad = 0.0;
  double heading_max_rad = 0.0;
  double speed_error_rms = 0.0;
  bool pass = false;
  double threshold_m = 0.1;  // default 10cm
};

// Manages consistency comparison mode: reference trajectory, received states,
// metrics computation, and report export.
class CompareMode {
public:
  CompareMode() = default;
  ~CompareMode() = default;

  // Set the reference trajectory from a document's lane centerline.
  // The reference is what the vehicle *should* follow.
  void setReferenceFromLane(const Lane& lane);
  const std::vector<GeoPoint>& referenceTrajectory() const { return reference_traj_; }

  // Push a received vehicle state (thread-safe).
  void pushState(const HilVehicleState& state);

  // Get the most recent N states (thread-safe).
  std::vector<HilVehicleState> getRecentStates(size_t max_count = 1000) const;

  // Compute consistency metrics between reference and recent states.
  ConsistencyMetrics computeMetrics() const;

  // Compute metrics for a single state projected onto the reference path.
  // Returns std::nullopt when the reference trajectory is empty.
  // `lateral_m` is the signed perpendicular distance from the state to the
  // nearest reference segment (positive = left of the path direction).
  std::optional<double> projectState(const HilVehicleState& state) const;

  // Set the lateral deviation threshold for PASS/FAIL.
  void setThreshold(double lateral_threshold_m) { threshold_ = lateral_threshold_m; }

  // Export report to CSV or JSON.
  bool exportCsv(const std::string& path) const;
  bool exportJson(const std::string& path) const;

  // Clear all buffers.
  void clear();

  // Check if reference trajectory is set.
  bool hasReference() const { return !reference_traj_.empty(); }

  // Check if any states have been received.
  bool hasStates() const;

private:
  std::vector<GeoPoint> reference_traj_;
  mutable std::deque<HilVehicleState> recent_states_;
  mutable std::mutex mutex_;
  double threshold_ = 0.1;  // 10cm default
  static constexpr size_t kMaxBufferSize = 1000;

  // Internal: project a state onto the reference polyline and return the
  // signed perpendicular distance (positive = left of path direction) and the
  // segment index of the nearest projection. `t` is the projection parameter
  // on the segment [0,1]; `seg_idx` is -1 when no segment was found.
  // Returns false when the reference trajectory is empty.
  bool projectPointOntoPath(const HilVehicleState& state,
                            double& lateral_signed,
                            double& seg_t,
                            int& seg_idx) const;
};

}  // namespace gme
