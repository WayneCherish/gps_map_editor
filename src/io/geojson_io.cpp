#include "io/geojson_io.hpp"

#include "core/geometry.hpp"
#include "io/io_internal.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace gme {
namespace {

using Json = nlohmann::json;

Json coordinates(const std::vector<GeoPoint>& points) {
  Json result = Json::array();
  for (const auto& point : points) {
    Json coordinate = Json::array({point.longitudeDeg, point.latitudeDeg});
    if (point.elevation) coordinate.push_back(*point.elevation);
    result.push_back(std::move(coordinate));
  }
  return result;
}

Json pointAttributes(const std::vector<GeoPoint>& points) {
  Json result = Json::array();
  for (const auto& point : points) {
    Json attributes = Json::array();
    for (const std::string& attribute : point.attributes) attributes.push_back(attribute);
    result.push_back(std::move(attributes));
  }
  return result;
}

Json lineFeature(const std::vector<GeoPoint>& points) {
  return {
      {"type", "Feature"},
      {"properties", Json::object()},
      {"geometry", {{"type", "LineString"}, {"coordinates", coordinates(points)}}},
  };
}

std::vector<GeoPoint> parseCoordinates(const Json& geometry) {
  if (!geometry.is_object() || geometry.value("type", "") != "LineString" ||
      !geometry.contains("coordinates") || !geometry["coordinates"].is_array()) {
    throw std::runtime_error("GeoJSON feature geometry must be a LineString");
  }
  std::vector<GeoPoint> points;
  for (const auto& coordinate : geometry["coordinates"]) {
    if (!coordinate.is_array() || coordinate.size() < 2) {
      throw std::runtime_error("GeoJSON position must contain longitude and latitude");
    }
    GeoPoint point;
    point.longitudeDeg = coordinate.at(0).get<double>();
    point.latitudeDeg = coordinate.at(1).get<double>();
    if (coordinate.size() >= 3 && !coordinate.at(2).is_null()) {
      point.elevation = coordinate.at(2).get<double>();
    }
    points.push_back(point);
  }
  return points;
}

void parsePointAttributes(const Json& properties, std::vector<GeoPoint>& points) {
  if (!properties.contains("pointAttributes") ||
      !properties["pointAttributes"].is_array()) {
    return;
  }
  const Json& attributes = properties["pointAttributes"];
  const std::size_t count = std::min(points.size(), attributes.size());
  for (std::size_t i = 0; i < count; ++i) {
    if (!attributes[i].is_array()) continue;
    for (const auto& attribute : attributes[i]) {
      if (attribute.is_string()) {
        const std::string key = normalizePointAttribute(attribute.get<std::string>());
        setPointAttribute(points[i], key, true);
      }
    }
  }
}

LaneDirection parseDirection(const std::string& direction) {
  if (direction == "backward") return LaneDirection::Backward;
  if (direction == "bidirectional") return LaneDirection::Bidirectional;
  return LaneDirection::Forward;
}

}  // namespace

Document readGeoJson(const std::filesystem::path& path) {
  try {
    const Json root = Json::parse(io_detail::readTextFile(path));
    if (!root.is_object() || root.value("type", "") != "FeatureCollection" ||
        !root.contains("features") || !root["features"].is_array()) {
      throw std::runtime_error("GeoJSON root must be a FeatureCollection");
    }

    Document document;
    document.schemaVersion = root.value("schemaVersion", 1);
    if (document.schemaVersion < 1 || document.schemaVersion > 2) {
      throw std::runtime_error("unsupported GeoJSON schema version");
    }
    if (root.contains("origin")) {
      const auto& origin = root["origin"];
      document.origin.latitudeDeg = origin.value("latitudeDeg", 0.0);
      document.origin.longitudeDeg = origin.value("longitudeDeg", 0.0);
      document.origin.elevation = origin.value("elevation", 0.0);
      document.origin.valid = origin.value("valid", true);
    }

    document.routes.clear();
    std::vector<GeoPoint> legacyTrack;
    for (const auto& feature : root["features"]) {
      if (!feature.is_object() || feature.value("type", "") != "Feature") continue;
      const auto& properties =
          feature.contains("properties") && feature["properties"].is_object()
              ? feature["properties"]
              : Json::object();
      const std::string role = properties.value("role", "");
      if (role == "rawTrack") {
        legacyTrack = parseCoordinates(feature.at("geometry"));
        continue;
      }
      if (role != "lane" && role != "route" && !role.empty()) continue;

      Lane lane;
      lane.centerline = parseCoordinates(feature.at("geometry"));
      lane.name = properties.value("name", path.stem().string());
      lane.kind = properties.value("kind", "work");
      lane.id = properties.value("id", lane.id);
      lane.width = properties.value("width", lane.width);
      lane.speedLimitKph = properties.value("speedLimitKph", lane.speedLimitKph);
      lane.direction =
          parseDirection(properties.value("direction", directionName(lane.direction)));
      lane.predecessorIds =
          properties.value("predecessorIds", std::vector<std::int64_t>{});
      lane.successorIds = properties.value("successorIds", std::vector<std::int64_t>{});
      parsePointAttributes(properties, lane.centerline);
      document.routes.push_back(std::move(lane));
    }

    if (document.routes.empty() && !legacyTrack.empty()) {
      Lane lane;
      lane.name = path.stem().string();
      lane.centerline = std::move(legacyTrack);
      document.routes.push_back(std::move(lane));
    }
    if (document.routes.empty()) throw std::runtime_error("GeoJSON project has no route feature");

    const int active = root.value("activeRoute", 0);
    document.activeRoute =
        std::clamp(active, 0, static_cast<int>(document.routes.size()) - 1);
    document.schemaVersion = 2;
    document.filePath = path;
    recomputeDerived(document);
    return document;
  } catch (const std::exception& error) {
    throw std::runtime_error("cannot read GeoJSON " + path.string() + ": " + error.what());
  }
}

void writeGeoJson(const Document& document, const std::filesystem::path& path) {
  try {
    Document output = document;
    recomputeDerived(output);
    Json features = Json::array();
    for (const Lane& lane : output.routes) {
      Json feature = lineFeature(lane.centerline);
      feature["properties"] = {
          {"role", "lane"},
          {"id", lane.id},
          {"name", lane.name},
          {"kind", lane.kind},
          {"width", lane.width},
          {"speedLimitKph", lane.speedLimitKph},
          {"direction", directionName(lane.direction)},
          {"predecessorIds", lane.predecessorIds},
          {"successorIds", lane.successorIds},
          {"pointAttributes", pointAttributes(lane.centerline)},
      };
      features.push_back(std::move(feature));
    }
    const Json root = {
        {"type", "FeatureCollection"},
        {"schemaVersion", 2},
        {"activeRoute", output.activeRoute},
        {"origin",
         {{"latitudeDeg", output.origin.latitudeDeg},
          {"longitudeDeg", output.origin.longitudeDeg},
          {"elevation", output.origin.elevation},
          {"valid", output.origin.valid}}},
        {"features", std::move(features)},
    };
    io_detail::writeTextAtomic(path, root.dump(2) + '\n');
  } catch (const std::exception& error) {
    throw std::runtime_error("cannot write GeoJSON " + path.string() + ": " + error.what());
  }
}

}  // namespace gme
