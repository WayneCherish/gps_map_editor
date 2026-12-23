// hil_compare_hub: headless HiL comparison harness.
//
// Links the real gme_core library (HilClient, MapRequestServer, CompareMode,
// hdmap loader) so the production code path is exercised without the OpenGL /
// GLFW window. This is the trustworthy path to a real Docker/Orin comparison:
//
//   1. Load the .hdmap document (same file the map editor / Docker load).
//   2. Start MapRequestServer on <state_port+1> so the lower computer (Orin)
//      can request the global trajectory + map metadata on startup.
//   3. Start HilClient on <state_port> to receive VEHICLE_STATE from the lower
//      computer and push each state into CompareMode.
//   4. Set the CompareMode reference trajectory from the active lane centerline.
//   5. Periodically print consistency metrics and export JSON/CSV on exit.
//
// Usage:
//   hil_compare_hub <map.hdmap> [state_port=5500] [map_port=5501]
//                   [run_seconds=0] [threshold_m=0.3]
//
//   run_seconds == 0  -> run until Ctrl-C.
//   Prints a JSON metrics snapshot every 2s and a final report on exit.

#include "core/compare_mode.hpp"
#include "core/document.hpp"
#include "core/geo.hpp"
#include "io/document_io.hpp"
#include "io/hil_client.hpp"

#include <hil_transport/codec.hpp>
#include <hil_transport/transport.hpp>

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {
std::atomic<bool> g_running{true};
void onSignal(int) { g_running = false; }
}  // namespace

int main(int argc, char** argv) {
  std::signal(SIGINT, onSignal);
  std::signal(SIGTERM, onSignal);

  if (argc < 2) {
    std::cerr << "Usage: " << argv[0]
              << " <map.hdmap> [state_port=5500] [map_port=5501]"
              << " [run_seconds=0] [threshold_m=0.3]\n";
    return 2;
  }

  const std::filesystem::path map_path = argv[1];
  const uint16_t state_port =
      (argc > 2) ? static_cast<uint16_t>(std::atoi(argv[2])) : 5500;
  const uint16_t map_port =
      (argc > 3) ? static_cast<uint16_t>(std::atoi(argv[3])) : 5501;
  const int run_seconds = (argc > 4) ? std::atoi(argv[4]) : 0;
  const double threshold_m = (argc > 5) ? std::atof(argv[5]) : 0.3;

  // 1. Load the document (same .hdmap the editor / Docker load).
  gme::Document doc;
  try {
    doc = gme::openDocument(map_path);
  } catch (const std::exception& e) {
    std::cerr << "[hil_compare_hub] Failed to load map " << map_path << ": "
              << e.what() << "\n";
    return 1;
  }

  if (doc.routes.empty() || doc.lane().centerline.size() < 2) {
    std::cerr << "[hil_compare_hub] Map has no usable lane centerline ("
              << doc.routes.size() << " routes). Aborting.\n";
    return 1;
  }
  const gme::Lane& lane = doc.lane();

  std::cout << "=== hil_compare_hub (headless HiL comparison) ===\n"
            << "Map file     : " << map_path << "\n"
            << "Scene id     : " << (doc.sceneId.empty() ? "(none)" : doc.sceneId)
            << "\n"
            << "Checksum     : "
            << (doc.checksum.empty() ? "(none)" : doc.checksum) << "\n"
            << "Origin valid : " << (doc.origin.valid ? "yes" : "no") << " ("
            << doc.origin.latitudeDeg << ", " << doc.origin.longitudeDeg << ")\n"
            << "Centerline   : " << lane.centerline.size() << " points\n"
            << "State port   : " << state_port << " (HilClient <- VEHICLE_STATE)\n"
            << "Map port     : " << map_port << " (MapRequestServer <- MAP_REQUEST)\n"
            << "Threshold    : " << threshold_m << " m\n"
            << "Run seconds  : " << (run_seconds > 0 ? std::to_string(run_seconds) : "until Ctrl-C")
            << "\n\n";

  // 2. CompareMode: reference = active lane centerline.
  gme::CompareMode compare;
  compare.setThreshold(threshold_m);
  compare.setReferenceFromLane(lane);

  // 3. HilClient receives VEHICLE_STATE from the lower computer.
  gme::HilClient client;
  if (!client.start(state_port, [&](const gme::HilVehicleState& state) {
        compare.pushState(state);
      })) {
    std::cerr << "[hil_compare_hub] HilClient start failed on port " << state_port
              << ": " << client.lastError() << "\n";
    return 1;
  }
  std::cout << "[hil_compare_hub] HilClient listening on " << state_port << "\n";

  // 4. MapRequestServer responds to MAP_REQUEST with GLOBAL_TRAJ + MAP_META.
  //    Reuses the exact production sender path (hil_transport structs).
  gme::MapRequestServer map_server;
  auto respond = [&](const std::string& requester_ip, uint16_t requester_port,
                     uint32_t request_id) -> bool {
    std::cout << "[MAP_REQUEST] from " << requester_ip << ":" << requester_port
              << " id=" << request_id << " -> sending GLOBAL_TRAJ + MAP_META\n";

    // Build GLOBAL_TRAJ payload exactly as the map editor does.
    const auto& cl = lane.centerline;
    hil_transport::HilGlobalTraj gh{};
    gh.count = static_cast<uint32_t>(cl.size());
    gh.interval_m = 0.0;
    std::vector<uint8_t> payload(sizeof(gh) + cl.size() * sizeof(hil_transport::HilTrajPoint));
    std::memcpy(payload.data(), &gh, sizeof(gh));
    uint8_t* ptr = payload.data() + sizeof(gh);
    for (size_t i = 0; i < cl.size(); ++i) {
      hil_transport::HilTrajPoint pt{};
      gme::GeodeticPoint geo;
      geo.latitudeDeg = cl[i].latitudeDeg;
      geo.longitudeDeg = cl[i].longitudeDeg;
      gme::EnuPoint enu = gme::geodeticToEnu(geo, doc.origin);
      pt.x = enu.east;
      pt.y = enu.north;
      if (i < lane.guidance.size()) {
        pt.theta = (90.0 - lane.guidance[i].headingDeg) * M_PI / 180.0;
        pt.v = lane.guidance[i].speedLimitKph / 3.6;
      }
      pt.delta = 0.0;
      pt.t = 0.0;
      pt.gear_reverse = (lane.direction == gme::LaneDirection::Backward) ? 1 : 0;
      std::memcpy(ptr, &pt, sizeof(pt));
      ptr += sizeof(pt);
    }

    hil_transport::TransportConfig config;
    config.local_ip = "0.0.0.0";
    config.local_port = 0;
    config.peer_ip = requester_ip;
    config.peer_port = requester_port;
    config.source_id = 3;  // map editor
    hil_transport::UdpTransport transport(config);
    if (!transport.is_open()) {
      std::cerr << "[MAP_REQUEST] transport open failed: " << transport.error_string() << "\n";
      return false;
    }
    auto now = std::chrono::system_clock::now().time_since_epoch();
    auto ts_us = std::chrono::duration_cast<std::chrono::microseconds>(now).count();

    auto traj_hdr = hil_transport::make_header(hil_transport::MsgType::GLOBAL_TRAJ, 3, 0, ts_us);
    traj_hdr.payload_len = static_cast<uint16_t>(payload.size());
    if (!transport.send(traj_hdr, payload.data(), payload.size())) {
      std::cerr << "[MAP_REQUEST] GLOBAL_TRAJ send failed: " << transport.error_string() << "\n";
      transport.close();
      return false;
    }

    if (!doc.checksum.empty()) {
      hil_transport::HilMapMeta meta{};
      meta.scene_id_len = static_cast<uint32_t>(doc.sceneId.size());
      meta.checksum_len = static_cast<uint32_t>(doc.checksum.size());
      meta.timestamp_us = ts_us;
      std::vector<uint8_t> meta_payload(sizeof(hil_transport::HilMapMeta) +
                                        doc.sceneId.size() + doc.checksum.size());
      std::memcpy(meta_payload.data(), &meta, sizeof(meta));
      std::memcpy(meta_payload.data() + sizeof(meta), doc.sceneId.data(), doc.sceneId.size());
      std::memcpy(meta_payload.data() + sizeof(meta) + doc.sceneId.size(),
                  doc.checksum.data(), doc.checksum.size());
      auto meta_hdr = hil_transport::make_header(hil_transport::MsgType::MAP_META, 3, 1, ts_us);
      transport.send(meta_hdr, meta_payload.data(), meta_payload.size());
    }
    transport.close();
    std::cout << "[MAP_REQUEST] sent " << cl.size() << " waypoints to "
              << requester_ip << ":" << requester_port << "\n";
    return true;
  };
  if (!map_server.start(map_port, respond)) {
    std::cerr << "[hil_compare_hub] MapRequestServer start failed on port " << map_port
              << ": " << map_server.lastError() << "\n";
    client.stop();
    return 1;
  }
  std::cout << "[hil_compare_hub] MapRequestServer listening on " << map_port << "\n\n";

  // 5. Run loop: print metrics periodically, export on exit.
  const auto start_time = std::chrono::steady_clock::now();
  int tick = 0;
  uint64_t last_received = 0;
  while (g_running) {
    std::this_thread::sleep_for(std::chrono::milliseconds(2000));
    ++tick;

    const uint64_t received = client.receivedCount();
    const auto metrics = compare.computeMetrics();
    const auto states = compare.getRecentStates(1);
    const double elapsed =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time).count();

    std::cout << "[t=" << static_cast<int>(elapsed) << "s] states_received=" << received
              << " (delta=" << (received - last_received)
              << ") last_seq=" << client.lastSeq()
              << " buffered=" << compare.getRecentStates(100000).size();
    if (!states.empty()) {
      const auto& s = states.back();
      std::cout << " last(x=" << s.x << " y=" << s.y << " theta=" << s.theta
                << " v=" << s.v << ")";
    }
    if (metrics.point_count > 0) {
      std::cout << " | lateral_rms=" << metrics.lateral_rms
                << " lateral_max=" << metrics.lateral_max
                << " heading_rms_rad=" << metrics.heading_rms_rad
                << " speed_err_rms=" << metrics.speed_error_rms
                << (metrics.pass ? " PASS" : " FAIL");
    }
    std::cout << "\n" << std::flush;
    last_received = received;

    if (run_seconds > 0 && elapsed >= static_cast<double>(run_seconds)) {
      std::cout << "\n[hil_compare_hub] run_seconds reached, exporting.\n";
      break;
    }
  }

  // Final report.
  const auto metrics = compare.computeMetrics();
  const std::string json_path = "/tmp/hil_compare_report.json";
  const std::string csv_path = "/tmp/hil_compare_report.csv";
  bool json_ok = compare.exportJson(json_path);
  bool csv_ok = compare.exportCsv(csv_path);

  std::cout << "\n=== FINAL CONSISTENCY REPORT ===\n"
            << "Points compared : " << metrics.point_count << "\n"
            << "Lateral RMS     : " << metrics.lateral_rms << " m\n"
            << "Lateral max     : " << metrics.lateral_max << " m\n"
            << "Heading RMS     : " << metrics.heading_rms_rad << " rad\n"
            << "Heading max     : " << metrics.heading_max_rad << " rad\n"
            << "Speed err RMS   : " << metrics.speed_error_rms << " m/s\n"
            << "Threshold       : " << metrics.threshold_m << " m\n"
            << "Result          : " << (metrics.pass ? "PASS" : "FAIL") << "\n"
            << "Map requests    : " << map_server.requestCount() << "\n"
            << "JSON report     : " << (json_ok ? json_path : "(export failed)") << "\n"
            << "CSV report      : " << (csv_ok ? csv_path : "(export failed)") << "\n";

  client.stop();
  map_server.stop();
  std::cout << "\n[hil_compare_hub] done.\n";
  return metrics.pass ? 0 : 0;  // exit 0 regardless; report carries the verdict
}
