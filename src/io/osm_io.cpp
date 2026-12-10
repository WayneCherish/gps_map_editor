#include "io/osm_io.hpp"

#include "core/geo.hpp"
#include "core/geometry.hpp"
#include "io/io_internal.hpp"

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace gme {
namespace {

struct OsmWay {
  std::vector<std::int64_t> nodeIds;
};

std::int64_t parseId(const char* text, const char* description) {
  try {
    std::size_t consumed = 0;
    const long long value = std::stoll(text, &consumed);
    if (text[consumed] != '\0') throw std::invalid_argument("id");
    return static_cast<std::int64_t>(value);
  } catch (const std::exception&) {
    throw std::runtime_error(std::string("invalid OSM ") + description + " id");
  }
}

double parseDouble(const std::string& text, const std::string& description, bool allowSuffix = false) {
  try {
    std::size_t consumed = 0;
    const double value = std::stod(text, &consumed);
    if (consumed == 0 || (!allowSuffix && consumed != text.size()) || !std::isfinite(value)) {
      throw std::invalid_argument("number");
    }
    return value;
  } catch (const std::exception&) {
    throw std::runtime_error("invalid " + description + ": " + text);
  }
}

std::string tagValue(const pugi::xml_node& parent, const std::string& key) {
  for (const auto tag : parent.children("tag")) {
    if (tag.attribute("k").value() == key) return tag.attribute("v").value();
  }
  return {};
}

std::vector<GeoPoint> wayPoints(std::int64_t wayId,
                                const std::map<std::int64_t, OsmWay>& ways,
                                const std::map<std::int64_t, GeoPoint>& nodes) {
  const auto way = ways.find(wayId);
  if (way == ways.end()) throw std::runtime_error("lanelet references missing way " + std::to_string(wayId));
  std::vector<GeoPoint> points;
  points.reserve(way->second.nodeIds.size());
  for (const auto nodeId : way->second.nodeIds) {
    const auto node = nodes.find(nodeId);
    if (node == nodes.end()) {
      throw std::runtime_error("way " + std::to_string(wayId) + " references missing node " +
                               std::to_string(nodeId));
    }
    points.push_back(node->second);
  }
  return points;
}

std::vector<double> cumulativeLengths(const std::vector<GeoPoint>& points) {
  std::vector<double> cumulative(points.size(), 0.0);
  for (std::size_t i = 1; i < points.size(); ++i) {
    cumulative[i] = cumulative[i - 1] + std::hypot(points[i].x - points[i - 1].x,
                                                   points[i].y - points[i - 1].y);
  }
  return cumulative;
}

GeoPoint interpolateAt(const std::vector<GeoPoint>& points, const std::vector<double>& cumulative,
                       double distance) {
  if (distance <= 0.0) return points.front();
  if (distance >= cumulative.back()) return points.back();
  const auto upper = std::upper_bound(cumulative.begin(), cumulative.end(), distance);
  const std::size_t right = static_cast<std::size_t>(upper - cumulative.begin());
  const std::size_t left = right - 1;
  const double segment = cumulative[right] - cumulative[left];
  if (segment <= 0.0) return points[right];
  const double ratio = (distance - cumulative[left]) / segment;
  GeoPoint point;
  point.latitudeDeg = points[left].latitudeDeg +
                      ratio * (points[right].latitudeDeg - points[left].latitudeDeg);
  point.longitudeDeg = points[left].longitudeDeg +
                       ratio * (points[right].longitudeDeg - points[left].longitudeDeg);
  point.x = points[left].x + ratio * (points[right].x - points[left].x);
  point.y = points[left].y + ratio * (points[right].y - points[left].y);
  if (points[left].elevation && points[right].elevation) {
    point.elevation = *points[left].elevation +
                      ratio * (*points[right].elevation - *points[left].elevation);
  }
  return point;
}

std::vector<GeoPoint> alignedMidpoints(std::vector<GeoPoint> left, std::vector<GeoPoint> right) {
  if (left.size() < 2 || right.size() < 2) {
    throw std::runtime_error("lanelet without centerline needs two-point left and right boundaries");
  }
  const LocalOrigin origin{left.front().latitudeDeg, left.front().longitudeDeg,
                           left.front().elevation.value_or(0.0), true};
  const EnuConverter converter(origin);
  const auto setLocal = [&converter, &origin](std::vector<GeoPoint>& points) {
    for (auto& point : points) {
      const auto enu = converter.toEnu({point.latitudeDeg, point.longitudeDeg,
                                        point.elevation.value_or(origin.elevation)});
      point.x = enu.east;
      point.y = enu.north;
    }
  };
  setLocal(left);
  setLocal(right);
  const auto leftCumulative = cumulativeLengths(left);
  const auto rightCumulative = cumulativeLengths(right);
  const double leftLength = leftCumulative.back();
  const double rightLength = rightCumulative.back();
  if (!(leftLength > 0.0) || !(rightLength > 0.0)) {
    throw std::runtime_error("lanelet boundaries must have non-zero length");
  }

  std::vector<double> fractions{0.0, 1.0};
  for (const double distance : leftCumulative) fractions.push_back(distance / leftLength);
  for (const double distance : rightCumulative) fractions.push_back(distance / rightLength);
  std::sort(fractions.begin(), fractions.end());
  fractions.erase(std::unique(fractions.begin(), fractions.end(), [](double a, double b) {
                    return std::abs(a - b) < 1e-12;
                  }),
                  fractions.end());

  std::vector<GeoPoint> centerline;
  centerline.reserve(fractions.size());
  for (const double fraction : fractions) {
    const GeoPoint leftPoint = interpolateAt(left, leftCumulative, fraction * leftLength);
    const GeoPoint rightPoint = interpolateAt(right, rightCumulative, fraction * rightLength);
    GeoPoint midpoint;
    midpoint.latitudeDeg = (leftPoint.latitudeDeg + rightPoint.latitudeDeg) / 2.0;
    midpoint.longitudeDeg = (leftPoint.longitudeDeg + rightPoint.longitudeDeg) / 2.0;
    midpoint.x = (leftPoint.x + rightPoint.x) / 2.0;
    midpoint.y = (leftPoint.y + rightPoint.y) / 2.0;
    if (leftPoint.elevation && rightPoint.elevation) {
      midpoint.elevation = (*leftPoint.elevation + *rightPoint.elevation) / 2.0;
    }
    centerline.push_back(midpoint);
  }
  return centerline;
}

LaneDirection parseOneWay(std::string value) {
  value = io_detail::lowercase(io_detail::trim(std::move(value)));
  if (value == "no" || value == "false" || value == "0") return LaneDirection::Bidirectional;
  if (value == "-1" || value == "reverse" || value == "backward") return LaneDirection::Backward;
  return LaneDirection::Forward;
}

std::string number(double value) {
  std::ostringstream output;
  output << std::setprecision(std::numeric_limits<double>::max_digits10) << value;
  return output.str();
}

void setDoubleAttribute(pugi::xml_node& node, const char* name, double value) {
  node.append_attribute(name) = number(value).c_str();
}

void appendTag(pugi::xml_node& parent, const char* key, const std::string& value) {
  auto tag = parent.append_child("tag");
  tag.append_attribute("k") = key;
  tag.append_attribute("v") = value.c_str();
}

void appendNodes(pugi::xml_node& osm, const std::vector<GeoPoint>& points,
                 std::int64_t& nextNodeId) {
  for (const auto& point : points) {
    auto node = osm.append_child("node");
    node.append_attribute("id") = static_cast<long long>(nextNodeId++);
    setDoubleAttribute(node, "lat", point.latitudeDeg);
    setDoubleAttribute(node, "lon", point.longitudeDeg);
    node.append_attribute("visible") = "true";
    if (point.elevation) appendTag(node, "ele", number(*point.elevation));
  }
}

void appendWay(pugi::xml_node& osm, std::int64_t wayId, std::int64_t firstNodeId,
               std::size_t pointCount, const char* type, const char* subtype = nullptr) {
  auto way = osm.append_child("way");
  way.append_attribute("id") = static_cast<long long>(wayId);
  for (std::size_t i = 0; i < pointCount; ++i) {
    auto node = way.append_child("nd");
    node.append_attribute("ref") = static_cast<long long>(firstNodeId + static_cast<std::int64_t>(i));
  }
  appendTag(way, "type", type);
  if (subtype) appendTag(way, "subtype", subtype);
}

}  // namespace

Document readOsm(const std::filesystem::path& path, std::int64_t laneId) {
  try {
    pugi::xml_document xml;
    const pugi::xml_parse_result parsed = xml.load_string(io_detail::readTextFile(path).c_str());
    if (!parsed) throw std::runtime_error(std::string("XML parse error: ") + parsed.description());
    const auto osm = xml.child("osm");
    if (!osm) throw std::runtime_error("OSM root element is missing");

    std::map<std::int64_t, GeoPoint> nodes;
    for (const auto node : osm.children("node")) {
      const auto id = parseId(node.attribute("id").value(), "node");
      GeoPoint point;
      point.latitudeDeg = parseDouble(node.attribute("lat").value(), "node latitude");
      point.longitudeDeg = parseDouble(node.attribute("lon").value(), "node longitude");
      const std::string elevation = tagValue(node, "ele");
      if (!elevation.empty()) point.elevation = parseDouble(elevation, "node elevation");
      nodes[id] = point;
    }

    std::map<std::int64_t, OsmWay> ways;
    for (const auto way : osm.children("way")) {
      const auto id = parseId(way.attribute("id").value(), "way");
      OsmWay parsedWay;
      for (const auto node : way.children("nd")) {
        parsedWay.nodeIds.push_back(parseId(node.attribute("ref").value(), "node reference"));
      }
      ways[id] = std::move(parsedWay);
    }

    pugi::xml_node selectedRelation;
    for (const auto relation : osm.children("relation")) {
      if (tagValue(relation, "type") != "lanelet") continue;
      const auto id = parseId(relation.attribute("id").value(), "relation");
      if (laneId == 0 || id == laneId) {
        selectedRelation = relation;
        break;
      }
    }
    if (!selectedRelation) {
      throw std::runtime_error(laneId == 0 ? "OSM contains no lanelet relation"
                                           : "OSM lanelet id not found: " + std::to_string(laneId));
    }

    std::optional<std::int64_t> leftId;
    std::optional<std::int64_t> rightId;
    std::optional<std::int64_t> centerlineId;
    Lane lane;
    lane.id = parseId(selectedRelation.attribute("id").value(), "relation");
    lane.name = tagValue(selectedRelation, "name");
    if (lane.name.empty()) lane.name = path.stem().string();
    lane.kind = tagValue(selectedRelation, "gme_kind");
    if (lane.kind.empty()) lane.kind = "work";
    for (const auto member : selectedRelation.children("member")) {
      const std::string role = member.attribute("role").value();
      const std::string type = member.attribute("type").value();
      const auto reference = parseId(member.attribute("ref").value(), "member reference");
      if (type == "way" && role == "left") leftId = reference;
      if (type == "way" && role == "right") rightId = reference;
      if (type == "way" && role == "centerline") centerlineId = reference;
      if (type == "relation" && role == "predecessor") {
        lane.predecessorIds.push_back(reference);
      }
      if (type == "relation" && role == "successor") {
        lane.successorIds.push_back(reference);
      }
    }

    if (centerlineId) {
      lane.centerline = wayPoints(*centerlineId, ways, nodes);
    } else {
      if (!leftId || !rightId) {
        throw std::runtime_error("lanelet needs centerline or both left and right boundaries");
      }
      lane.centerline = alignedMidpoints(wayPoints(*leftId, ways, nodes),
                                         wayPoints(*rightId, ways, nodes));
    }
    if (lane.centerline.empty()) throw std::runtime_error("selected lanelet has no points");

    const std::string width = tagValue(selectedRelation, "width");
    if (!width.empty()) lane.width = parseDouble(width, "lane width", true);
    const std::string speed = tagValue(selectedRelation, "speed_limit");
    if (!speed.empty()) lane.speedLimitKph = parseDouble(speed, "speed limit", true);
    lane.direction = parseOneWay(tagValue(selectedRelation, "one_way"));

    Document document;
    document.routes.clear();
    document.routes.push_back(std::move(lane));
    document.activeRoute = 0;
    document.filePath = path;
    recomputeDerived(document);
    return document;
  } catch (const std::exception& error) {
    throw std::runtime_error("cannot read OSM " + path.string() + ": " + error.what());
  }
}

void writeOsm(const Document& document, const std::filesystem::path& path) {
  try {
    Document output = document;
    recomputeDerived(output);
    if (!output.origin.valid) throw std::runtime_error("OSM export needs a valid origin");

    std::vector<const Lane*> routes;
    for (const Lane& lane : output.routes) {
      if (lane.centerline.size() >= 2) routes.push_back(&lane);
    }
    if (routes.empty()) {
      throw std::runtime_error("OSM export needs a route with at least two points");
    }

    pugi::xml_document xml;
    auto declaration = xml.append_child(pugi::node_declaration);
    declaration.append_attribute("version") = "1.0";
    declaration.append_attribute("encoding") = "UTF-8";
    auto osm = xml.append_child("osm");
    osm.append_attribute("version") = "0.6";
    osm.append_attribute("generator") = "gps_map_editor";

    std::int64_t nextNodeId = 1;
    std::int64_t nextWayId = 1;
    std::int64_t nextRelationId = 1;
    std::set<std::int64_t> usedRelationIds;

    for (const Lane* route : routes) {
      const auto boundaries = generateBoundaries(route->centerline, route->width, output.origin);

      const std::int64_t leftFirst = nextNodeId;
      appendNodes(osm, boundaries.left, nextNodeId);
      const std::int64_t rightFirst = nextNodeId;
      appendNodes(osm, boundaries.right, nextNodeId);
      const std::int64_t centerFirst = nextNodeId;
      appendNodes(osm, route->centerline, nextNodeId);

      const std::int64_t leftWay = nextWayId++;
      const std::int64_t rightWay = nextWayId++;
      const std::int64_t centerWay = nextWayId++;
      appendWay(osm, leftWay, leftFirst, boundaries.left.size(), "line_thin", "solid");
      appendWay(osm, rightWay, rightFirst, boundaries.right.size(), "line_thin", "solid");
      appendWay(osm, centerWay, centerFirst, route->centerline.size(), "centerline");

      std::int64_t relationId = route->id;
      if (relationId <= 0 || usedRelationIds.count(relationId) != 0) {
        while (usedRelationIds.count(nextRelationId) != 0) ++nextRelationId;
        relationId = nextRelationId;
      }
      usedRelationIds.insert(relationId);

      auto relation = osm.append_child("relation");
      relation.append_attribute("id") = static_cast<long long>(relationId);
      const auto appendMember = [&relation](const char* type, const char* role,
                                            std::int64_t id) {
        auto member = relation.append_child("member");
        member.append_attribute("type") = type;
        member.append_attribute("role") = role;
        member.append_attribute("ref") = static_cast<long long>(id);
      };
      appendMember("way", "left", leftWay);
      appendMember("way", "right", rightWay);
      appendMember("way", "centerline", centerWay);
      for (const auto id : route->predecessorIds) {
        appendMember("relation", "predecessor", id);
      }
      for (const auto id : route->successorIds) {
        appendMember("relation", "successor", id);
      }
      appendTag(relation, "type", "lanelet");
      appendTag(relation, "subtype", "road");
      appendTag(relation, "location", "urban");
      appendTag(relation, "one_way",
                route->direction == LaneDirection::Bidirectional
                    ? "no"
                    : route->direction == LaneDirection::Backward ? "-1" : "yes");
      appendTag(relation, "speed_limit", number(route->speedLimitKph));
      appendTag(relation, "width", number(route->width));
      appendTag(relation, "name", route->name);
      appendTag(relation, "gme_kind", route->kind);
    }

    std::ostringstream xmlOutput;
    xml.save(xmlOutput, "  ", pugi::format_default, pugi::encoding_utf8);
    io_detail::writeTextAtomic(path, xmlOutput.str());

    const auto yamlPath = path.parent_path() / "map_projector_info.yaml";
    std::ostringstream yaml;
    yaml << std::setprecision(std::numeric_limits<double>::max_digits10)
         << "projector_type: LocalCartesian\n"
         << "vertical_datum: WGS84\n"
         << "map_origin:\n"
         << "  latitude: " << output.origin.latitudeDeg << '\n'
         << "  longitude: " << output.origin.longitudeDeg << '\n'
         << "  altitude: " << output.origin.elevation << '\n';
    io_detail::writeTextAtomic(yamlPath, yaml.str());
  } catch (const std::exception& error) {
    throw std::runtime_error("cannot write OSM " + path.string() + ": " + error.what());
  }
}

}  // namespace gme
