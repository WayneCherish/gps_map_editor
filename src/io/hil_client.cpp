#include "io/hil_client.hpp"

#include <hil_transport/codec.hpp>

#include <cstring>
#include <chrono>
#include <ctime>

namespace gme {

MapMetaSender::~MapMetaSender() = default;

bool MapMetaSender::sendOnce(const std::string& target_ip, uint16_t target_port,
                             const std::string& scene_id, const std::string& checksum) {
  hil_transport::TransportConfig config;
  config.local_ip = "0.0.0.0";
  config.local_port = 0;  // ephemeral
  config.peer_ip = target_ip;
  config.peer_port = target_port;
  config.source_id = 3;  // map editor
  hil_transport::UdpTransport transport(config);
  if (!transport.is_open()) {
    last_error_ = "bind failed: " + transport.error_string();
    return false;
  }

  // Build MAP_META payload: HilMapMeta header + scene_id + checksum (no padding).
  hil_transport::HilMapMeta meta{};
  meta.scene_id_len = static_cast<uint32_t>(scene_id.size());
  meta.checksum_len = static_cast<uint32_t>(checksum.size());
  auto now = std::chrono::system_clock::now();
  auto duration = now.time_since_epoch();
  meta.timestamp_us =
      std::chrono::duration_cast<std::chrono::microseconds>(duration).count();

  std::vector<uint8_t> payload(sizeof(hil_transport::HilMapMeta) + scene_id.size() +
                               checksum.size());
  std::memcpy(payload.data(), &meta, sizeof(meta));
  std::memcpy(payload.data() + sizeof(meta), scene_id.data(), scene_id.size());
  std::memcpy(payload.data() + sizeof(meta) + scene_id.size(), checksum.data(),
              checksum.size());

  auto timestamp = std::chrono::system_clock::now().time_since_epoch();
  auto timestamp_us =
      std::chrono::duration_cast<std::chrono::microseconds>(timestamp).count();
  auto header = hil_transport::make_header(hil_transport::MsgType::MAP_META, 3, 0,
                                           timestamp_us);
  if (!transport.send(header, payload.data(), payload.size())) {
    last_error_ = "send failed: " + transport.error_string();
    return false;
  }
  return true;
}

HilClient::~HilClient() { stop(); }

bool HilClient::start(uint16_t port, StateCallback callback) {
  if (running_.load()) {
    last_error_ = "HilClient already running";
    return false;
  }
  running_.store(true);
  received_.store(0);
  last_seq_.store(0);
  last_error_.clear();
  try {
    receive_thread_ = std::thread([this, port, callback]() {
      receiveLoop(port, callback);
    });
  } catch (const std::exception& e) {
    running_.store(false);
    last_error_ = std::string("failed to start receive thread: ") + e.what();
    return false;
  }
  return true;
}

void HilClient::stop() {
  if (!running_.load() && !receive_thread_.joinable()) {
    return;
  }
  running_.store(false);
  if (receive_thread_.joinable()) {
    receive_thread_.join();
  }
}

void HilClient::receiveLoop(uint16_t port, StateCallback callback) {
  hil_transport::TransportConfig config;
  config.local_ip = "0.0.0.0";
  config.local_port = port;
  config.peer_ip = "127.0.0.1";
  config.peer_port = port;
  config.source_id = 3;  // map editor
  hil_transport::UdpTransport transport(config);
  if (!transport.is_open()) {
    last_error_ = "bind failed: " + transport.error_string();
    running_.store(false);
    return;
  }

  std::vector<uint8_t> buffer(65536);
  while (running_.load()) {
    hil_transport::HilHeader header{};
    size_t payload_len = 0;
    if (!transport.recv(header, buffer.data(), buffer.size(), payload_len)) {
      // recv() times out (SO_RCVTIMEO); loop again while still running.
      continue;
    }
    if (header.magic != hil_transport::MAGIC) {
      continue;
    }
    received_.store(received_.load() + 1);
    last_seq_.store(header.seq);

    const auto msg_type = static_cast<hil_transport::MsgType>(header.msg_type);
    if (msg_type == hil_transport::MsgType::VEHICLE_STATE &&
        payload_len >= sizeof(hil_transport::HilVehicleState)) {
      hil_transport::HilVehicleState raw{};
      std::memcpy(&raw, buffer.data(), sizeof(hil_transport::HilVehicleState));
      HilVehicleState state;
      state.timestamp_us = raw.ts_us;
      state.x = raw.x;
      state.y = raw.y;
      state.theta = raw.theta;
      state.v = raw.v;
      state.delta = raw.delta;
      state.gear = raw.gear;
      state.beta = raw.beta;
      if (callback) {
        callback(state);
      }
    }
    // CONTROL_CMD / CTRL_FRAME are ignored in the first pass; they can be
    // surfaced later for closed-loop or control-frame overlays.
  }

  transport.close();
}



// MapRequestServer implementation
MapRequestServer::~MapRequestServer() { stop(); }

bool MapRequestServer::start(uint16_t port, RespondCallback callback) {
  if (running_.load()) {
    last_error_ = "MapRequestServer already running";
    return false;
  }
  running_.store(true);
  request_count_.store(0);
  last_error_.clear();
  try {
    receive_thread_ = std::thread([this, port, callback]() {
      receiveLoop(port, callback);
    });
  } catch (const std::exception& e) {
    running_.store(false);
    last_error_ = std::string("failed to start receive thread: ") + e.what();
    return false;
  }
  return true;
}

void MapRequestServer::stop() {
  if (!running_.load() && !receive_thread_.joinable()) {
    return;
  }
  running_.store(false);
  if (receive_thread_.joinable()) {
    receive_thread_.join();
  }
}

void MapRequestServer::receiveLoop(uint16_t port, RespondCallback callback) {
  hil_transport::TransportConfig config;
  config.local_ip = "0.0.0.0";
  config.local_port = port;
  config.peer_ip = "127.0.0.1";  // will be updated from received packet
  config.peer_port = port;
  config.source_id = 3;  // map editor
  hil_transport::UdpTransport transport(config);
  if (!transport.is_open()) {
    last_error_ = "bind failed: " + transport.error_string();
    running_.store(false);
    return;
  }

  std::vector<uint8_t> buffer(65536);
  while (running_.load()) {
    hil_transport::HilHeader header{};
    size_t payload_len = 0;
    if (!transport.recv(header, buffer.data(), buffer.size(), payload_len)) {
      continue;  // timeout
    }
    if (header.magic != hil_transport::MAGIC) {
      continue;
    }

    const auto msg_type = static_cast<hil_transport::MsgType>(header.msg_type);
    if (msg_type == hil_transport::MsgType::MAP_REQUEST &&
        payload_len >= sizeof(hil_transport::HilMapRequest)) {
      request_count_.store(request_count_.load() + 1);

      hil_transport::HilMapRequest req{};
      std::memcpy(&req, buffer.data(), sizeof(req));

      // Use the actual sender address recorded by recvfrom() so the response
      // reaches the real requester, not a hard-coded Orin IP.
      std::string requester_ip = transport.last_sender_ip();
      uint16_t requester_port = transport.last_sender_port();

      if (callback) {
        callback(requester_ip, requester_port, req.request_id);
      }
    }
  }

  transport.close();
}
}  // namespace gme
