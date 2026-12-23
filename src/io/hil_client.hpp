#pragma once

#include "core/compare_mode.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <thread>

// Reuse the single-sourced transport/protocol definitions instead of
// re-implementing the wire format here (avoids copy-drift with hil_orin /
// hil_gateway). The include path is wired up in CMakeLists.txt.
#include "hil_transport/transport.hpp"
#include "hil_transport/protocol.hpp"

namespace gme {

// Document forward-decl; the concrete type lives in core/document.hpp.
class Document;

// Publishes MAP_META (msg_type=9) so the lower computer / gateway can verify
// all three ends (Docker / map editor / Orin) loaded the same map. Sends once
// on demand (e.g., when HiL mode starts) or periodically if desired.
class MapMetaSender {
public:
  MapMetaSender() = default;
  ~MapMetaSender();

  MapMetaSender(const MapMetaSender&) = delete;
  MapMetaSender& operator=(const MapMetaSender&) = delete;

  // Send MAP_META to `target_ip:target_port`. `scene_id` and `checksum` are the
  // map identification fields from the loaded .hdmap file. Returns true on
  // success, false on bind/send failure (see lastError()).
  bool sendOnce(const std::string& target_ip, uint16_t target_port,
                const std::string& scene_id, const std::string& checksum);

  const std::string& lastError() const { return last_error_; }

private:
  std::string last_error_;
};

// Server that listens on port 5501 for MAP_REQUEST (msg_type=10) from Orin.
// When a request arrives, converts the loaded Document's centerline into
// GLOBAL_TRAJ + MAP_META and sends them back to the requester.
//
// Thread model: a background receive thread decodes MAP_REQUEST, then calls
// `respondCallback` on the main thread (via a queue) so that the Document can
// be read safely without locking the receive loop. For the first pass we read
// the Document directly (single-threaded map editing) and send synchronously.
class MapRequestServer {
public:
  using RespondCallback =
      std::function<bool(const std::string& requester_ip, uint16_t requester_port,
                         uint32_t request_id)>;

  MapRequestServer() = default;
  ~MapRequestServer();

  MapRequestServer(const MapRequestServer&) = delete;
  MapRequestServer& operator=(const MapRequestServer&) = delete;

  // Start listening on `port`. `callback` is invoked when a MAP_REQUEST is
  // received; it should convert the current document to GLOBAL_TRAJ + MAP_META
  // and send them to `requester_ip:requester_port`. Returns false on bind
  // failure (see lastError()).
  bool start(uint16_t port, RespondCallback callback);

  // Signal the receive thread to stop and join it.
  void stop();

  bool isRunning() const { return running_.load(); }
  const std::string& lastError() const { return last_error_; }

  uint64_t requestCount() const { return request_count_.load(); }

private:
  void receiveLoop(uint16_t port, RespondCallback callback);

  std::thread receive_thread_;
  std::atomic<bool> running_{false};
  std::atomic<uint64_t> request_count_{0};
  std::string last_error_;
};

// Lightweight UDP receiver for the HiL consistency-compare mode. Wraps
// hil_transport::UdpTransport, runs a background receive thread, decodes
// VEHICLE_STATE / CONTROL_CMD messages, and forwards vehicle states through a
// callback so CompareMode can cache them.
class HilClient {
public:
  using StateCallback = std::function<void(const HilVehicleState&)>;

  HilClient() = default;
  ~HilClient();

  HilClient(const HilClient&) = delete;
  HilClient& operator=(const HilClient&) = delete;

  // Bind to `port` and start receiving. `callback` fires on every decoded
  // VEHICLE_STATE. Returns false on bind failure (see lastError()).
  bool start(uint16_t port, StateCallback callback);

  // Signal the receive thread to stop and join it.
  void stop();

  bool isRunning() const { return running_.load(); }
  const std::string& lastError() const { return last_error_; }

  // Loss / packet counters, forwarded from hil_transport::PacketStats.
  uint64_t receivedCount() const { return received_.load(); }
  uint32_t lastSeq() const { return last_seq_.load(); }

private:
  void receiveLoop(uint16_t port, StateCallback callback);

  std::thread receive_thread_;
  std::atomic<bool> running_{false};
  std::atomic<uint64_t> received_{0};
  std::atomic<uint32_t> last_seq_{0};
  std::string last_error_;
};

}  // namespace gme
