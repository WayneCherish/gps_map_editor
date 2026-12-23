#include "core/compare_mode.hpp"
#include <cassert>
#include <cmath>
#include <iostream>

void testCompareMode() {
  std::cout << "=== Test CompareMode ===" << std::endl;
  
  gme::CompareMode mode;
  
  // Test 1: Initially empty
  assert(!mode.hasReference());
  assert(!mode.hasStates());
  std::cout << "Test 1 passed: initially empty" << std::endl;
  
  // Test 2: Set reference from lane
  gme::Lane lane;
  lane.name = "test_lane";
  for (int i = 0; i < 10; ++i) {
    gme::GeoPoint pt;
    pt.x = i * 1.0;
    pt.y = 0.0;
    pt.azimuthDeg = 0.0;
    lane.centerline.push_back(pt);
  }
  mode.setReferenceFromLane(lane);
  assert(mode.hasReference());
  assert(mode.referenceTrajectory().size() == 10);
  std::cout << "Test 2 passed: reference set" << std::endl;
  
  // Test 3: Push states
  for (int i = 0; i < 5; ++i) {
    gme::HilVehicleState state;
    state.timestamp_us = 1000000 + i * 100000;
    state.x = i * 1.0 + 0.05;  // slight offset
    state.y = 0.02;            // slight lateral deviation
    state.theta = 0.0;
    state.v = 1.0;
    mode.pushState(state);
  }
  assert(mode.hasStates());
  auto states = mode.getRecentStates();
  assert(states.size() == 5);
  std::cout << "Test 3 passed: states pushed" << std::endl;
  
  // Test 4: Compute metrics
  auto metrics = mode.computeMetrics();
  assert(metrics.point_count == 5);
  assert(metrics.lateral_rms > 0.0);
  assert(metrics.lateral_rms < 0.1);  // should be small
  std::cout << "Test 4 passed: metrics computed (lateral_rms=" 
            << metrics.lateral_rms << " m)" << std::endl;
  
  // Test 5: Buffer size limit
  for (int i = 0; i < 1500; ++i) {
    gme::HilVehicleState state;
    state.timestamp_us = 2000000 + i * 1000;
    state.x = i * 0.1;
    mode.pushState(state);
  }
  states = mode.getRecentStates();
  assert(states.size() == 1000);  // capped at kMaxBufferSize
  std::cout << "Test 5 passed: buffer capped at 1000" << std::endl;
  
  // Test 6: Clear
  mode.clear();
  assert(!mode.hasReference());
  assert(!mode.hasStates());
  std::cout << "Test 6 passed: clear works" << std::endl;
  
  // Test 7: Perpendicular projection accuracy (Phase 4.4)
  // Straight reference path along x-axis from (0,0) to (9,0).
  // A state at (4.5, 0.3) must yield lateral deviation ~0.3 m, not the
  // nearest-vertex distance (~0.5 m to vertex (4,0) or (5,0)).
  {
    gme::CompareMode proj;
    gme::Lane l2;
    l2.name = "proj_test";
    for (int i = 0; i <= 9; ++i) {
      gme::GeoPoint pt;
      pt.x = i * 1.0;
      pt.y = 0.0;
      pt.azimuthDeg = 0.0;
      l2.centerline.push_back(pt);
    }
    proj.setReferenceFromLane(l2);

    gme::HilVehicleState s;
    s.x = 4.5;
    s.y = 0.3;
    s.theta = 0.0;
    auto lat = proj.projectState(s);
    assert(lat.has_value());
    // Signed distance: path goes +x, state is +y side => positive (left).
    assert(std::abs(*lat - 0.3) < 1e-9);
    std::cout << "Test 7 passed: perpendicular projection (lat=" << *lat << " m)" << std::endl;

    // Right-side offset must be negative.
    s.y = -0.25;
    lat = proj.projectState(s);
    assert(lat.has_value());
    assert(std::abs(*lat + 0.25) < 1e-9);
    std::cout << "Test 7b passed: negative lateral (lat=" << *lat << " m)" << std::endl;

    // Exactly on the path => zero.
    s.y = 0.0;
    lat = proj.projectState(s);
    assert(lat.has_value());
    assert(std::abs(*lat) < 1e-9);
    std::cout << "Test 7c passed: on-path zero" << std::endl;
  }

  // Test 8: Threshold setter + PASS/FAIL switch
  {
    gme::CompareMode th;
    gme::Lane l3;
    l3.name = "thr_test";
    for (int i = 0; i < 10; ++i) {
      gme::GeoPoint pt;
      pt.x = i * 1.0;
      pt.y = 0.0;
      pt.azimuthDeg = 0.0;
      l3.centerline.push_back(pt);
    }
    th.setReferenceFromLane(l3);
    gme::HilVehicleState s;
    s.x = 4.5;
    s.y = 0.3;  // 0.3 m deviation
    s.theta = 0.0;
    th.pushState(s);

    th.setThreshold(0.1);
    auto m = th.computeMetrics();
    assert(!m.pass);
    assert(std::abs(m.lateral_rms - 0.3) < 1e-9);

    th.setThreshold(1.0);
    m = th.computeMetrics();
    assert(m.pass);
    std::cout << "Test 8 passed: threshold switch (0.1 FAIL / 1.0 PASS)" << std::endl;
  }

  // Test 9: Diagonal path projection
  // Path from (0,0) to (10,10) (45 deg). A state at (5.5, 5.5) offset
  // perpendicularly by (0.2, -0.2) -> perpendicular distance ~0.283 m.
  {
    gme::CompareMode diag;
    gme::Lane l4;
    l4.name = "diag_test";
    for (int i = 0; i <= 10; ++i) {
      gme::GeoPoint pt;
      pt.x = i * 1.0;
      pt.y = i * 1.0;
      pt.azimuthDeg = 45.0;
      l4.centerline.push_back(pt);
    }
    diag.setReferenceFromLane(l4);

    gme::HilVehicleState s;
    // Point offset from (5,5) toward (6,4) direction: (5.2, 4.8)
    s.x = 5.2;
    s.y = 4.8;
    s.theta = M_PI / 4.0;
    auto lat = diag.projectState(s);
    assert(lat.has_value());
    // Perpendicular distance from (5.2,4.8) to line y=x is |5.2-4.8|/sqrt(2)
    const double expected = std::abs(5.2 - 4.8) / std::sqrt(2.0);
    assert(std::abs(std::abs(*lat) - expected) < 1e-9);
    std::cout << "Test 9 passed: diagonal projection (lat=" << *lat
              << ", expected +/-" << expected << ")" << std::endl;
  }

  std::cout << "=== All CompareMode tests passed ===" << std::endl;
}

int main() {
  try {
    testCompareMode();
    return 0;
  } catch (const std::exception& e) {
    std::cerr << "Test failed: " << e.what() << std::endl;
    return 1;
  }
}
