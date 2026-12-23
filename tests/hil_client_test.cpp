#include "io/hil_client.hpp"
#include "core/compare_mode.hpp"
#include <iostream>
#include <atomic>
#include <chrono>
#include <thread>

int main() {
  std::cout << "=== HilClient Integration Test ===" << std::endl;
  
  gme::CompareMode mode;
  gme::HilClient client;
  
  std::atomic<int> state_count{0};
  
  // Start client on port 15500
  uint16_t port = 15500;
  std::cout << "Starting HilClient on port " << port << "..." << std::endl;
  
  if (!client.start(port, [&](const gme::HilVehicleState& state) {
    mode.pushState(state);
    state_count.fetch_add(1);
  })) {
    std::cerr << "Failed to start: " << client.lastError() << std::endl;
    return 1;
  }
  
  std::cout << "HilClient running, waiting for packets..." << std::endl;
  
  // Wait for 3 seconds
  std::this_thread::sleep_for(std::chrono::seconds(3));
  
  client.stop();
  
  std::cout << "\nReceived " << state_count.load() << " states" << std::endl;
  std::cout << "Client received count: " << client.receivedCount() << std::endl;
  std::cout << "Last seq: " << client.lastSeq() << std::endl;
  
  if (state_count.load() > 0) {
    auto states = mode.getRecentStates();
    std::cout << "Cached states: " << states.size() << std::endl;
    
    if (!states.empty()) {
      const auto& last = states.back();
      std::cout << "Last state: x=" << last.x << " y=" << last.y 
                << " theta=" << last.theta << " v=" << last.v << std::endl;
    }
  }
  
  if (state_count.load() >= 100) {
    std::cout << "\n✅ Test PASSED: received " << state_count.load() << " states in 3s" << std::endl;
    return 0;
  } else {
    std::cout << "\n❌ Test FAILED: expected >=100 states, got " << state_count.load() << std::endl;
    return 1;
  }
}
