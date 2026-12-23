#include "core/compare_mode.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace gme {

void CompareMode::setReferenceFromLane(const Lane& lane) {
  std::lock_guard<std::mutex> lock(mutex_);
  reference_traj_ = lane.centerline;
}

void CompareMode::pushState(const HilVehicleState& state) {
  std::lock_guard<std::mutex> lock(mutex_);
  recent_states_.push_back(state);
  // Keep buffer size bounded
  while (recent_states_.size() > kMaxBufferSize) {
    recent_states_.pop_front();
  }
}

std::vector<HilVehicleState> CompareMode::getRecentStates(size_t max_count) const {
  std::lock_guard<std::mutex> lock(mutex_);
  const size_t count = std::min(max_count, recent_states_.size());
  std::vector<HilVehicleState> result;
  result.reserve(count);
  // Return the most recent states
  auto it = recent_states_.end();
  for (size_t i = 0; i < count; ++i) {
    --it;
    result.push_back(*it);
  }
  std::reverse(result.begin(), result.end());
  return result;
}

// ---------------------------------------------------------------------------
// Core geometry: project a vehicle state onto the reference polyline and
// return the signed perpendicular distance (positive = left of path
// direction).  The projection is clamped to the segment so the distance is
// the true point-to-segment distance, not a nearest-vertex distance.
// ---------------------------------------------------------------------------
bool CompareMode::projectPointOntoPath(const HilVehicleState& state,
                                       double& lateral_signed,
                                       double& seg_t,
                                       int& seg_idx) const {
  lateral_signed = 0.0;
  seg_t = 0.0;
  seg_idx = -1;

  if (reference_traj_.size() < 2) {
    return false;
  }

  // Scan every segment, keep the one with the smallest distance.
  double min_dist_sq = 1e30;
  int best_seg = -1;
  double best_t = 0.0;

  for (size_t i = 0; i + 1 < reference_traj_.size(); ++i) {
    const auto& a = reference_traj_[i];
    const auto& b = reference_traj_[i + 1];
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double seg_len_sq = dx * dx + dy * dy;

    // Projection parameter on the infinite line through a->b.
    double t = 0.0;
    if (seg_len_sq > 1e-12) {
      t = ((state.x - a.x) * dx + (state.y - a.y) * dy) / seg_len_sq;
      // Clamp so the closest point stays on the segment.
      t = std::max(0.0, std::min(1.0, t));
    }

    // Closest point on the clamped segment.
    const double cx = a.x + t * dx;
    const double cy = a.y + t * dy;
    const double ex = state.x - cx;
    const double ey = state.y - cy;
    const double dist_sq = ex * ex + ey * ey;

    if (dist_sq < min_dist_sq) {
      min_dist_sq = dist_sq;
      best_seg = static_cast<int>(i);
      best_t = t;
    }
  }

  if (best_seg < 0) {
    return false;
  }

  seg_idx = best_seg;
  seg_t = best_t;

  // Signed perpendicular distance via 2D cross product:
  //   cross = seg_dir x (state - seg_start)
  // positive => state is to the left of the path direction.
  const auto& a = reference_traj_[best_seg];
  const auto& b = reference_traj_[best_seg + 1];
  const double dx = b.x - a.x;
  const double dy = b.y - a.y;
  const double cross = dx * (state.y - a.y) - dy * (state.x - a.x);
  const double seg_len = std::sqrt(dx * dx + dy * dy);
  lateral_signed = (seg_len > 1e-12) ? (cross / seg_len) : 0.0;

  return true;
}

std::optional<double> CompareMode::projectState(const HilVehicleState& state) const {
  std::lock_guard<std::mutex> lock(mutex_);
  if (reference_traj_.empty()) {
    return std::nullopt;
  }
  double lat_signed = 0.0;
  double seg_t = 0.0;
  int seg_idx = -1;
  if (!projectPointOntoPath(state, lat_signed, seg_t, seg_idx)) {
    return std::nullopt;
  }
  return lat_signed;
}

ConsistencyMetrics CompareMode::computeMetrics() const {
  std::lock_guard<std::mutex> lock(mutex_);
  ConsistencyMetrics metrics;
  metrics.threshold_m = threshold_;

  if (reference_traj_.empty() || recent_states_.empty()) {
    return metrics;
  }

  double lateral_sum_sq = 0.0;
  double lateral_max = 0.0;
  double heading_sum_sq = 0.0;
  double heading_max = 0.0;

  size_t count = 0;
  for (const auto& state : recent_states_) {
    double lat_signed = 0.0;
    double seg_t = 0.0;
    int seg_idx = -1;
    if (!projectPointOntoPath(state, lat_signed, seg_t, seg_idx)) {
      continue;
    }

    const double lat_dev = std::abs(lat_signed);

    // Heading deviation: tangent direction at the projected segment.
    const auto& a = reference_traj_[seg_idx];
    const auto& b = reference_traj_[seg_idx + 1];
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    double seg_heading_rad = 0.0;
    if (dx * dx + dy * dy > 1e-12) {
      seg_heading_rad = std::atan2(dy, dx);
    } else {
      seg_heading_rad = a.azimuthDeg * M_PI / 180.0;
    }
    double head_dev = state.theta - seg_heading_rad;
    while (head_dev > M_PI) head_dev -= 2.0 * M_PI;
    while (head_dev < -M_PI) head_dev += 2.0 * M_PI;
    const double head_dev_abs = std::abs(head_dev);

    lateral_sum_sq += lat_dev * lat_dev;
    lateral_max = std::max(lateral_max, lat_dev);
    heading_sum_sq += head_dev_abs * head_dev_abs;
    heading_max = std::max(heading_max, head_dev_abs);
    ++count;
  }

  if (count > 0) {
    metrics.point_count = static_cast<uint32_t>(count);
    metrics.lateral_rms = std::sqrt(lateral_sum_sq / count);
    metrics.lateral_max = lateral_max;
    metrics.heading_rms_rad = std::sqrt(heading_sum_sq / count);
    metrics.heading_max_rad = heading_max;
    metrics.pass = (metrics.lateral_rms < threshold_);
  }

  return metrics;
}

bool CompareMode::exportCsv(const std::string& path) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::ofstream file(path);
  if (!file.is_open()) return false;

  file << "timestamp_us,x,y,theta,v,delta,gear,beta\n";
  file << std::fixed << std::setprecision(6);
  for (const auto& state : recent_states_) {
    file << state.timestamp_us << ","
         << state.x << "," << state.y << ","
         << state.theta << "," << state.v << ","
         << state.delta << "," << state.gear << ","
         << state.beta << "\n";
  }
  return file.good();
}

bool CompareMode::exportJson(const std::string& path) const {
  std::lock_guard<std::mutex> lock(mutex_);
  std::ofstream file(path);
  if (!file.is_open()) return false;

  const auto metrics = computeMetrics();

  file << "{\n";
  file << "  \"summary\": {\n";
  file << "    \"point_count\": " << metrics.point_count << ",\n";
  file << "    \"lateral_rms\": " << metrics.lateral_rms << ",\n";
  file << "    \"lateral_max\": " << metrics.lateral_max << ",\n";
  file << "    \"heading_rms_rad\": " << metrics.heading_rms_rad << ",\n";
  file << "    \"heading_max_rad\": " << metrics.heading_max_rad << ",\n";
  file << "    \"threshold_m\": " << metrics.threshold_m << ",\n";
  file << "    \"pass\": " << (metrics.pass ? "true" : "false") << "\n";
  file << "  },\n";
  file << "  \"states\": [\n";

  for (size_t i = 0; i < recent_states_.size(); ++i) {
    const auto& s = recent_states_[i];
    file << "    {\n";
    file << "      \"timestamp_us\": " << s.timestamp_us << ",\n";
    file << "      \"x\": " << s.x << ",\n";
    file << "      \"y\": " << s.y << ",\n";
    file << "      \"theta\": " << s.theta << ",\n";
    file << "      \"v\": " << s.v << ",\n";
    file << "      \"delta\": " << s.delta << ",\n";
    file << "      \"gear\": " << s.gear << ",\n";
    file << "      \"beta\": " << s.beta << "\n";
    file << "    }" << (i + 1 < recent_states_.size() ? "," : "") << "\n";
  }

  file << "  ]\n";
  file << "}\n";
  return file.good();
}

void CompareMode::clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  reference_traj_.clear();
  recent_states_.clear();
}

bool CompareMode::hasStates() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return !recent_states_.empty();
}

}  // namespace gme
