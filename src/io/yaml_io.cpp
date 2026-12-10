#include "io/yaml_io.hpp"

#include "core/geo.hpp"
#include "core/geometry.hpp"
#include "io/io_internal.hpp"

#include <cctype>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace gme {
namespace {

// ---------------------------------------------------------------------------
// Minimal YAML subset parser
//
// Supports the features used by the rtk_demos waypoint format:
//   * block mappings and block sequences,
//   * sequences whose items sit at the same indentation as their parent key,
//   * inline flow mappings ({x: 1, y: 2}) and flow sequences ([a, b]),
//   * single- and double-quoted scalars,
//   * '#' comments (quote- and brace-aware).
// ---------------------------------------------------------------------------

struct YNode {
  enum Type { Scalar, Map, Seq } type = Scalar;
  std::string scalar;
  std::vector<std::pair<std::string, YNode>> map;
  std::vector<YNode> seq;
};

struct RawLine {
  int indent = 0;
  std::string text;
  int no = 0;
};

bool isSpace(unsigned char c) { return std::isspace(c) != 0; }

std::string stripComment(const std::string& line) {
  bool inSingle = false;
  bool inDouble = false;
  int brace = 0;
  int bracket = 0;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (inSingle) {
      if (c == '\'') inSingle = false;
      continue;
    }
    if (inDouble) {
      if (c == '\\' && i + 1 < line.size()) {
        ++i;
        continue;
      }
      if (c == '"') inDouble = false;
      continue;
    }
    if (c == '\'') {
      inSingle = true;
      continue;
    }
    if (c == '"') {
      inDouble = true;
      continue;
    }
    if (c == '{') { ++brace; continue; }
    if (c == '}') { --brace; continue; }
    if (c == '[') { ++bracket; continue; }
    if (c == ']') { --bracket; continue; }
    if (c == '#' && brace == 0 && bracket == 0 &&
        (i == 0 || isSpace(static_cast<unsigned char>(line[i - 1])))) {
      return line.substr(0, i);
    }
  }
  return line;
}

std::vector<RawLine> preprocess(const std::string& contents) {
  std::vector<RawLine> result;
  std::istringstream stream(contents);
  std::string raw;
  int no = 0;
  while (std::getline(stream, raw)) {
    ++no;
    if (!raw.empty() && raw.back() == '\r') raw.pop_back();
    std::string stripped = stripComment(raw);
    while (!stripped.empty() && isSpace(static_cast<unsigned char>(stripped.back()))) {
      stripped.pop_back();
    }
    if (io_detail::trim(stripped).empty()) continue;
    int indent = 0;
    while (indent < static_cast<int>(stripped.size()) && stripped[indent] == ' ') ++indent;
    result.push_back({indent, stripped.substr(indent), no});
  }
  return result;
}

std::string unquote(std::string value) {
  value = io_detail::trim(value);
  if (value.size() >= 2 &&
      ((value.front() == '"' && value.back() == '"') ||
       (value.front() == '\'' && value.back() == '\''))) {
    const char quote = value.front();
    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 1; i + 1 < value.size(); ++i) {
      const char c = value[i];
      if (quote == '"' && c == '\\' && i + 1 < value.size() - 1) {
        const char next = value[i + 1];
        switch (next) {
          case 'n': out.push_back('\n'); break;
          case 't': out.push_back('\t'); break;
          case 'r': out.push_back('\r'); break;
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '0': out.push_back('\0'); break;
          default: out.push_back(next); break;
        }
        ++i;
        continue;
      }
      if (quote == '\'' && c == '\'' && i + 1 < value.size() - 1 && value[i + 1] == '\'') {
        out.push_back('\'');
        ++i;
        continue;
      }
      out.push_back(c);
    }
    return out;
  }
  return value;
}

bool isSeqItem(const std::string& text) {
  return text == "-" || (text.size() >= 2 && text[0] == '-' && text[1] == ' ');
}

// Returns {key, rest} for a "key: value" line, or {"",""} when the line is not
// a block mapping entry (e.g. a flow collection or a bare scalar).
std::pair<std::string, std::string> splitMappingEntry(const std::string& text) {
  if (text.empty() || text.front() == '{' || text.front() == '[') return {"", ""};
  bool inSingle = false;
  bool inDouble = false;
  int brace = 0;
  int bracket = 0;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const char c = text[i];
    if (inSingle) {
      if (c == '\'') inSingle = false;
      continue;
    }
    if (inDouble) {
      if (c == '\\' && i + 1 < text.size()) {
        ++i;
        continue;
      }
      if (c == '"') inDouble = false;
      continue;
    }
    if (c == '\'') { inSingle = true; continue; }
    if (c == '"') { inDouble = true; continue; }
    if (c == '{') { ++brace; continue; }
    if (c == '}') { --brace; continue; }
    if (c == '[') { ++bracket; continue; }
    if (c == ']') { --bracket; continue; }
    if (c == ':' && brace == 0 && bracket == 0) {
      const bool followedBySpaceOrEnd =
          i + 1 >= text.size() || isSpace(static_cast<unsigned char>(text[i + 1]));
      if (!followedBySpaceOrEnd) continue;
      return {unquote(io_detail::trim(text.substr(0, i))),
              i + 1 < text.size() ? text.substr(i + 1) : ""};
    }
  }
  return {"", ""};
}

std::vector<std::string> splitFlow(const std::string& inner, char delim) {
  std::vector<std::string> out;
  bool inSingle = false;
  bool inDouble = false;
  int depth = 0;
  std::size_t start = 0;
  for (std::size_t i = 0; i < inner.size(); ++i) {
    const char c = inner[i];
    if (inSingle) {
      if (c == '\'') inSingle = false;
      continue;
    }
    if (inDouble) {
      if (c == '\\' && i + 1 < inner.size()) {
        ++i;
        continue;
      }
      if (c == '"') inDouble = false;
      continue;
    }
    if (c == '\'') { inSingle = true; continue; }
    if (c == '"') { inDouble = true; continue; }
    if (c == '{' || c == '[') { ++depth; continue; }
    if (c == '}' || c == ']') { --depth; continue; }
    if (c == delim && depth == 0) {
      out.push_back(inner.substr(start, i - start));
      start = i + 1;
    }
  }
  out.push_back(inner.substr(start));
  return out;
}

YNode parseFlowMap(const std::string& text) {
  YNode node;
  node.type = YNode::Map;
  const std::size_t open = text.find('{');
  const std::size_t close = text.rfind('}');
  if (open == std::string::npos || close == std::string::npos || close <= open) return node;
  const std::string inner = text.substr(open + 1, close - open - 1);
  for (const std::string& part : splitFlow(inner, ',')) {
    const auto entry = splitMappingEntry(part);
    if (entry.first.empty()) continue;
    YNode value;
    value.type = YNode::Scalar;
    value.scalar = unquote(io_detail::trim(entry.second));
    node.map.emplace_back(entry.first, std::move(value));
  }
  return node;
}

YNode parseFlowSeq(const std::string& text) {
  YNode node;
  node.type = YNode::Seq;
  const std::size_t open = text.find('[');
  const std::size_t close = text.rfind(']');
  if (open == std::string::npos || close == std::string::npos || close <= open) return node;
  const std::string inner = text.substr(open + 1, close - open - 1);
  for (const std::string& part : splitFlow(inner, ',')) {
    YNode value;
    value.type = YNode::Scalar;
    value.scalar = unquote(io_detail::trim(part));
    if (!value.scalar.empty()) node.seq.push_back(std::move(value));
  }
  return node;
}

YNode parseInline(const std::string& text) {
  const std::string trimmed = io_detail::trim(text);
  YNode node;
  if (trimmed.empty()) return node;
  if (trimmed.front() == '{') return parseFlowMap(trimmed);
  if (trimmed.front() == '[') return parseFlowSeq(trimmed);
  node.type = YNode::Scalar;
  node.scalar = unquote(trimmed);
  return node;
}

YNode parseNode(const std::vector<RawLine>& lines, std::size_t& index, int parentIndent);
YNode parseMapEntries(const std::vector<RawLine>& lines, std::size_t& index, int indent);
YNode parseSeq(const std::vector<RawLine>& lines, std::size_t& index, int indent);

YNode parseMapEntries(const std::vector<RawLine>& lines, std::size_t& index, int indent) {
  YNode node;
  node.type = YNode::Map;
  while (index < lines.size()) {
    const RawLine& line = lines[index];
    if (line.indent != indent) break;
    if (isSeqItem(line.text)) break;
    const auto entry = splitMappingEntry(line.text);
    if (entry.first.empty()) break;
    ++index;
    const std::string rest = io_detail::trim(entry.second);
    YNode value;
    if (rest.empty()) {
      if (index < lines.size() && lines[index].indent > indent) {
        value = parseNode(lines, index, indent);
      } else if (index < lines.size() && lines[index].indent == indent &&
                 isSeqItem(lines[index].text)) {
        // Block sequence nested at the parent key's own indentation.
        value = parseSeq(lines, index, indent);
      }
    } else {
      value = parseInline(rest);
    }
    node.map.emplace_back(entry.first, std::move(value));
  }
  return node;
}

YNode parseSeq(const std::vector<RawLine>& lines, std::size_t& index, int indent) {
  YNode node;
  node.type = YNode::Seq;
  while (index < lines.size()) {
    const RawLine& line = lines[index];
    if (line.indent != indent || !isSeqItem(line.text)) break;
    std::size_t p = 1;  // first char is '-'
    while (p < line.text.size() && line.text[p] == ' ') ++p;
    const int contentIndent = indent + static_cast<int>(p);
    const std::string rest = p < line.text.size() ? line.text.substr(p) : "";
    ++index;
    const std::string trimmed = io_detail::trim(rest);
    YNode value;
    if (trimmed.empty()) {
      if (index < lines.size() && lines[index].indent > indent) {
        value = parseNode(lines, index, indent);
      }
    } else {
      const auto entry = splitMappingEntry(trimmed);
      if (!entry.first.empty()) {
        YNode mapNode;
        mapNode.type = YNode::Map;
        mapNode.map.emplace_back(entry.first, parseInline(io_detail::trim(entry.second)));
        const YNode more = parseMapEntries(lines, index, contentIndent);
        for (auto& kv : more.map) mapNode.map.push_back(std::move(kv));
        value = std::move(mapNode);
      } else {
        value = parseInline(trimmed);
      }
    }
    node.seq.push_back(std::move(value));
  }
  return node;
}

YNode parseNode(const std::vector<RawLine>& lines, std::size_t& index, int /*parentIndent*/) {
  const RawLine& line = lines[index];
  if (isSeqItem(line.text)) return parseSeq(lines, index, line.indent);
  const auto entry = splitMappingEntry(line.text);
  if (!entry.first.empty()) return parseMapEntries(lines, index, line.indent);
  YNode node;
  node.type = YNode::Scalar;
  node.scalar = unquote(io_detail::trim(line.text));
  ++index;
  return node;
}

YNode parseYaml(const std::string& contents) {
  const std::vector<RawLine> lines = preprocess(contents);
  std::size_t index = 0;
  if (lines.empty()) {
    YNode node;
    return node;
  }
  return parseNode(lines, index, -1);
}

// ---------------------------------------------------------------------------
// Tree -> Document
// ---------------------------------------------------------------------------

const YNode* findKey(const YNode& map, const std::string& key) {
  if (map.type != YNode::Map) return nullptr;
  for (const auto& entry : map.map) {
    if (entry.first == key) return &entry.second;
  }
  return nullptr;
}

std::string asString(const YNode* node, const std::string& fallback = {}) {
  if (!node || node->type != YNode::Scalar) return fallback;
  return node->scalar;
}

double asDouble(const YNode* node, double fallback) {
  if (!node || node->type != YNode::Scalar) return fallback;
  try {
    std::size_t consumed = 0;
    const double value = std::stod(node->scalar, &consumed);
    if (consumed != node->scalar.size() || !std::isfinite(value)) return fallback;
    return value;
  } catch (const std::exception&) {
    return fallback;
  }
}

bool isLocalPoiLike(const GeoPoint& point) {
  // Local-frame points arrive with x/y set and lat/lon left at zero; geo-frame
  // points arrive the other way around. (lat==0 && lon==0 is vanishingly
  // unlikely for real map data.)
  return point.latitudeDeg == 0.0 && point.longitudeDeg == 0.0;
}

LaneDirection parseDirection(const std::string& text) {
  if (text == "reverse") return LaneDirection::Backward;
  return LaneDirection::Forward;
}

const char* emitDirection(LaneDirection direction) {
  return direction == LaneDirection::Backward ? "reverse" : "forward";
}

}  // namespace

Document readYaml(const std::filesystem::path& path) {
  const std::string contents = io_detail::readTextFile(path);
  const YNode root = parseYaml(contents);
  if (root.type != YNode::Map) {
    throw std::runtime_error("YAML root must be a mapping");
  }

  Document document;
  document.schemaVersion = 2;
  document.name = asString(findKey(root, "name"));
  document.filePath = path;

  if (const YNode* projection = findKey(root, "projection")) {
    if (const YNode* origin = findKey(*projection, "origin")) {
      document.origin.latitudeDeg = asDouble(findKey(*origin, "latitude"), 0.0);
      document.origin.longitudeDeg = asDouble(findKey(*origin, "longitude"), 0.0);
      document.origin.elevation = asDouble(findKey(*origin, "altitude"), 0.0);
      document.origin.valid = true;
    }
  }

  document.routes.clear();
  if (const YNode* segments = findKey(root, "segments")) {
    if (segments->type == YNode::Seq) {
      for (const YNode& segment : segments->seq) {
        if (segment.type != YNode::Map) continue;
        Lane lane;
        lane.name = asString(findKey(segment, "id"), "segment");
        lane.kind = "work";
        lane.direction = parseDirection(asString(findKey(segment, "direction"), "forward"));
        const double speedLimitMps =
            asDouble(findKey(segment, "speed_limit_mps"), lane.speedLimitKph / 3.6);
        lane.speedLimitKph = speedLimitMps * 3.6;
        const std::string frame = asString(findKey(segment, "frame"), "local");
        if (const YNode* points = findKey(segment, "points")) {
          if (points->type == YNode::Seq) {
            for (const YNode& point : points->seq) {
              if (point.type != YNode::Map) continue;
              GeoPoint geo;
              if (frame == "geo") {
                geo.latitudeDeg = asDouble(findKey(point, "latitude"), 0.0);
                geo.longitudeDeg = asDouble(findKey(point, "longitude"), 0.0);
              } else {
                geo.x = asDouble(findKey(point, "x"), 0.0);
                geo.y = asDouble(findKey(point, "y"), 0.0);
              }
              lane.centerline.push_back(geo);
            }
          }
        }
        document.routes.push_back(std::move(lane));
      }
    }
  }

  document.pois.clear();
  if (const YNode* pois = findKey(root, "pois")) {
    if (pois->type == YNode::Seq) {
      for (const YNode& node : pois->seq) {
        if (node.type != YNode::Map) continue;
        Poi poi;
        poi.id = asString(findKey(node, "id"));
        poi.type = asString(findKey(node, "type"));
        poi.frame = asString(findKey(node, "frame"), "local");
        if (const YNode* segmentId = findKey(node, "segment_id")) {
          poi.segmentId = segmentId->scalar;
        }
        if (const YNode* yaw = findKey(node, "yaw_deg")) poi.yawDeg = asDouble(yaw, 0.0);
        if (const YNode* gate = findKey(node, "gate_id")) poi.gateId = gate->scalar;
        if (const YNode* note = findKey(node, "note")) poi.note = note->scalar;
        if (poi.frame == "geo") {
          poi.latitudeDeg = asDouble(findKey(node, "latitude"), 0.0);
          poi.longitudeDeg = asDouble(findKey(node, "longitude"), 0.0);
        } else {
          poi.x = asDouble(findKey(node, "x"), 0.0);
          poi.y = asDouble(findKey(node, "y"), 0.0);
        }
        document.pois.push_back(std::move(poi));
      }
    }
  }

  // Fill in the missing coordinate side for every point / POI so the rest of
  // the editor (which works in both ENU and geodetic) sees consistent data.
  if (document.origin.valid) {
    const EnuConverter converter(document.origin);
    for (Lane& lane : document.routes) {
      for (GeoPoint& point : lane.centerline) {
        if (isLocalPoiLike(point)) {
          const GeodeticPoint geo = converter.toGeodetic({point.x, point.y, 0.0});
          point.latitudeDeg = geo.latitudeDeg;
          point.longitudeDeg = geo.longitudeDeg;
          // Carry the ellipsoidal height returned by the inverse projection so
          // that recomputeDerived() re-derives x/y from exactly the same
          // ellipsoidal point (origin.elevation is only a close approximation
          // far from the origin and would drift by ~0.3 m at 70 km).
          point.elevation = geo.elevation;
        } else {
          const EnuPoint enu = converter.toEnu(
              {point.latitudeDeg, point.longitudeDeg,
               point.elevation.value_or(converter.origin().elevation)});
          point.x = enu.east;
          point.y = enu.north;
        }
      }
    }
    for (Poi& poi : document.pois) {
      if (poi.frame == "geo") {
        const EnuPoint enu = converter.toEnu(
            {poi.latitudeDeg, poi.longitudeDeg, converter.origin().elevation});
        poi.x = enu.east;
        poi.y = enu.north;
      } else if (poi.latitudeDeg == 0.0 && poi.longitudeDeg == 0.0) {
        const GeodeticPoint geo = converter.toGeodetic({poi.x, poi.y, 0.0});
        poi.latitudeDeg = geo.latitudeDeg;
        poi.longitudeDeg = geo.longitudeDeg;
      }
    }
  }

  recomputeDerived(document);
  return document;
}

// ---------------------------------------------------------------------------
// Document -> YAML
// ---------------------------------------------------------------------------

namespace {

bool needsQuoting(const std::string& value) {
  if (value.empty()) return true;
  for (unsigned char c : value) {
    if (c > 127) return true;
  }
  const char first = value.front();
  if (first == '-' || first == '?' || first == ':' || first == ',' || first == '[' ||
      first == ']' || first == '{' || first == '}' || first == '#' || first == '&' ||
      first == '*' || first == '!' || first == '|' || first == '>' || first == '\'' ||
      first == '"' || first == '%' || first == '@' || first == '`') {
    return true;
  }
  if (value.find(": ") != std::string::npos) return true;
  if (value.find(" #") != std::string::npos) return true;
  if (value.find('\n') != std::string::npos) return true;
  return false;
}

std::string yamlScalar(const std::string& value) {
  if (!needsQuoting(value)) return value;
  std::string out = "\"";
  for (char c : value) {
    if (c == '"') out += "\\\"";
    else if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else out.push_back(c);
  }
  out.push_back('"');
  return out;
}

std::string documentName(const Document& document) {
  if (!document.name.empty()) return document.name;
  if (!document.routes.empty() && !document.routes.front().name.empty()) {
    return document.routes.front().name;
  }
  if (!document.filePath.empty()) return document.filePath.stem().string();
  return "map";
}

}  // namespace

void writeYaml(const Document& document, const std::filesystem::path& path) {
  Document output = document;
  recomputeDerived(output);

  std::ostringstream out;
  out << std::setprecision(std::numeric_limits<double>::max_digits10);

  out << "format_version: \"1.0\"\n";
  out << "name: " << yamlScalar(documentName(output)) << '\n';
  out << "projection:\n";
  out << "  type: enu\n";
  out << "  origin:\n";
  out << "    latitude: " << output.origin.latitudeDeg << '\n';
  out << "    longitude: " << output.origin.longitudeDeg << '\n';
  out << "    altitude: " << output.origin.elevation << '\n';

  out << "pois:\n";
  if (output.pois.empty()) {
    out << "  []\n";
  } else {
    for (const Poi& poi : output.pois) {
      out << "  - id: " << yamlScalar(poi.id) << '\n';
      out << "    type: " << yamlScalar(poi.type) << '\n';
      out << "    frame: " << yamlScalar(poi.frame.empty() ? "local" : poi.frame) << '\n';
      if (!poi.segmentId.empty()) {
        out << "    segment_id: " << yamlScalar(poi.segmentId) << '\n';
      }
      if (poi.frame == "geo") {
        out << "    latitude: " << poi.latitudeDeg << '\n';
        out << "    longitude: " << poi.longitudeDeg << '\n';
      } else {
        out << "    x: " << poi.x << '\n';
        out << "    y: " << poi.y << '\n';
      }
      if (poi.yawDeg) out << "    yaw_deg: " << *poi.yawDeg << '\n';
      if (poi.gateId) out << "    gate_id: " << yamlScalar(*poi.gateId) << '\n';
      if (poi.note) out << "    note: " << yamlScalar(*poi.note) << '\n';
    }
  }

  out << "segments:\n";
  for (const Lane& lane : output.routes) {
    out << "  - id: " << yamlScalar(lane.name.empty() ? "route" : lane.name) << '\n';
    out << "    direction: " << emitDirection(lane.direction) << '\n';
    out << "    speed_limit_mps: " << (lane.speedLimitKph / 3.6) << '\n';
    out << "    frame: local\n";
    out << "    points:\n";
    for (const GeoPoint& point : lane.centerline) {
      out << "      - {x: " << point.x << ", y: " << point.y << "}\n";
    }
    if (lane.centerline.empty()) {
      out << "      []\n";
    }
  }

  io_detail::writeTextAtomic(path, out.str());
}

}  // namespace gme
