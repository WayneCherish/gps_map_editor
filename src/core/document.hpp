#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gme {

// Canonical attribute keys used in files and commands.
inline constexpr std::array<const char*, 7> kPointAttributeKeys = {
    "stop", "gate", "berth_wait", "lane_change_start", "lane_change_end", "unload",
    "charge"};

// Short ASCII labels for the in-window panels.
inline constexpr std::array<const char*, 7> kPointAttributeLabels = {
    "stop", "gate", "berth-wait", "lc-start", "lc-end", "unload", "charge"};

struct GeoPoint {
  double latitudeDeg = 0.0;
  double longitudeDeg = 0.0;
  double x = 0.0;
  double y = 0.0;
  double azimuthDeg = 0.0;
  std::optional<double> elevation;
  // Custom map semantics attached to this point (parking, gate, ...).
  std::vector<std::string> attributes;
};

enum class LaneDirection { Forward, Backward, Bidirectional };

// One project groups every track that was recorded or edited on the same tile
// map. The project metadata travels with the map file so the editor can tell
// which basemap a track belongs to.
struct ProjectInfo {
  std::string id;
  std::string name;
  std::string createdAt;  // ISO-8601 UTC, e.g. "2026-12-11T06:00:00Z"
  std::string description;
};

// Basemap (tile map) the project is edited on. Center/zoom restore the last
// camera view; source records where the tiles come from.
struct BasemapInfo {
  std::string source;  // tile URL template or local tile root
  double centerLatitudeDeg = 0.0;
  double centerLongitudeDeg = 0.0;
  double zoom = 0.0;
  // min_lon, min_lat, max_lon, max_lat; empty when the extent is unknown.
  std::optional<std::array<double, 4>> bbox;
  bool valid = false;  // center/zoom were read from the file
};

// One anchor pair used by the two-point alignment: a picked track node in the
// fictitious frame and the matching real position on the tile map.
struct AlignAnchor {
  GeoPoint track;
  GeoPoint map;
};

// Alignment that was baked into a track's coordinates. Stored so the fitted
// scale/rotation and the anchor pairs stay traceable after saving.
struct LaneAlignment {
  bool applied = false;
  double scale = 1.0;
  double rotationDeg = 0.0;
  double residualM = 0.0;
  std::string appliedAt;  // ISO-8601 UTC
  std::vector<AlignAnchor> anchors;
};

// A Lane is one editable track in the project. Several tracks may be loaded at
// the same time; they may overlap and are edited independently.
struct Lane {
  std::int64_t id = 1;
  std::string name = "route";
  std::string kind = "work";  // "work", "charge" or any custom label
  // Lifecycle: "raw" (imported, untouched), "edited", "final".
  std::string status = "raw";
  std::string sourcePath;    // file the track was imported from; empty if native
  std::string sourceFormat;  // "csv", "geojson", "osm", "yaml", ...
  std::string importedAt;    // ISO-8601 UTC
  // Fitted track→map similarity baked into centerline; applied == false when
  // the track was never aligned.
  LaneAlignment alignment;
  std::vector<GeoPoint> centerline;
  double width = 3.5;
  double speedLimitKph = 30.0;
  LaneDirection direction = LaneDirection::Forward;
  std::vector<std::int64_t> predecessorIds;
  std::vector<std::int64_t> successorIds;
};

// A point of interest that lives outside a route's centerline (parking spots,
// gate waits, ...). Comes from the rtk_demos YAML format and is round-tripped
// verbatim. Both ENU (x/y) and geodetic coordinates are kept so the file can
// be re-emitted in its original frame.
struct Poi {
  std::string id;
  std::string type;       // "parking", "gate_wait", ...
  std::string frame;      // "local" -> x/y ; "geo" -> latitude/longitude
  std::string segmentId;  // optional link to a segment id; empty when absent
  // "project" -> visible on every track; "track" -> only on trackId.
  std::string scope = "project";
  std::string trackId;    // segment id of the owning track when scope == "track"
  double x = 0.0;         // ENU east (local frame)
  double y = 0.0;         // ENU north
  double latitudeDeg = 0.0;
  double longitudeDeg = 0.0;
  std::optional<double> yawDeg;
  std::optional<std::string> gateId;
  std::optional<std::string> note;
};

struct LocalOrigin {
  double latitudeDeg = 0.0;
  double longitudeDeg = 0.0;
  double elevation = 0.0;
  bool valid = false;
};

struct Document {
  int schemaVersion = 2;
  std::string name;
  ProjectInfo project;
  BasemapInfo basemap;
  LocalOrigin origin;
  std::vector<Lane> routes;
  std::vector<Poi> pois;
  int activeRoute = 0;
  std::filesystem::path filePath;

  // Returns the route currently being edited, creating one if needed.
  Lane& lane() {
    if (routes.empty()) routes.emplace_back();
    if (activeRoute < 0 || activeRoute >= static_cast<int>(routes.size())) activeRoute = 0;
    return routes[static_cast<std::size_t>(activeRoute)];
  }
  const Lane& lane() const {
    if (routes.empty()) {
      static const Lane emptyLane;
      return emptyLane;
    }
    const int index = std::clamp(activeRoute, 0, static_cast<int>(routes.size()) - 1);
    return routes[static_cast<std::size_t>(index)];
  }
};

inline bool hasPointAttribute(const GeoPoint& point, const std::string& key) {
  return std::find(point.attributes.begin(), point.attributes.end(), key) !=
         point.attributes.end();
}

inline void setPointAttribute(GeoPoint& point, const std::string& key, bool enabled) {
  const auto found = std::find(point.attributes.begin(), point.attributes.end(), key);
  if (enabled) {
    if (found == point.attributes.end()) point.attributes.push_back(key);
  } else if (found != point.attributes.end()) {
    point.attributes.erase(found);
  }
}

// Returns true when the attribute was added, false when it was removed.
inline bool togglePointAttribute(GeoPoint& point, const std::string& key) {
  const bool enabled = !hasPointAttribute(point, key);
  setPointAttribute(point, key, enabled);
  return enabled;
}

inline std::string normalizePointAttribute(std::string name) {
  for (char& character : name) {
    character = static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    if (character == '-') character = '_';
  }
  if (name == "lc_start") name = "lane_change_start";
  if (name == "lc_end") name = "lane_change_end";
  if (name == "berth" || name == "berthwait") name = "berth_wait";
  if (name == "parking") name = "stop";
  if (name == "unloading") name = "unload";
  if (name == "charging") name = "charge";
  return name;
}

inline bool isKnownPointAttribute(const std::string& key) {
  return std::find(kPointAttributeKeys.begin(), kPointAttributeKeys.end(), key) !=
         kPointAttributeKeys.end();
}

inline std::string directionName(LaneDirection direction) {
  switch (direction) {
    case LaneDirection::Forward: return "forward";
    case LaneDirection::Backward: return "backward";
    case LaneDirection::Bidirectional: return "bidirectional";
  }
  return "forward";
}

}  // namespace gme
