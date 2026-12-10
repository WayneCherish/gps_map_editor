#include "io/csv_io.hpp"

#include "core/geometry.hpp"
#include "io/io_internal.hpp"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace gme {
namespace {

constexpr std::size_t kNoColumn = std::numeric_limits<std::size_t>::max();

std::vector<std::string> splitCsvLine(const std::string& line) {
  std::vector<std::string> fields;
  std::size_t begin = 0;
  while (true) {
    const std::size_t comma = line.find(',', begin);
    if (comma == std::string::npos) {
      fields.push_back(io_detail::trim(line.substr(begin)));
      break;
    }
    fields.push_back(io_detail::trim(line.substr(begin, comma - begin)));
    begin = comma + 1;
  }
  return fields;
}

bool isHeader(const std::vector<std::string>& fields) {
  for (const auto& field : fields) {
    const std::string name = io_detail::lowercase(field);
    if (name == "lat" || name == "latitude" || name == "lon" || name == "lng" ||
        name == "longitude" || name == "ele" || name == "elevation" || name == "alt" ||
        name == "altitude" || name == "x" || name == "y" || name == "azimuth") {
      return true;
    }
  }
  return false;
}

double parseNumber(const std::string& text, std::size_t lineNumber, const char* field) {
  try {
    std::size_t consumed = 0;
    const double value = std::stod(text, &consumed);
    if (consumed != text.size() || !std::isfinite(value)) throw std::invalid_argument("number");
    return value;
  } catch (const std::exception&) {
    throw std::runtime_error("invalid " + std::string(field) + " at CSV line " +
                             std::to_string(lineNumber));
  }
}

std::size_t findColumn(const std::vector<std::string>& fields,
                       const std::vector<std::string>& names) {
  for (std::size_t i = 0; i < fields.size(); ++i) {
    const std::string field = io_detail::lowercase(fields[i]);
    for (const auto& name : names) {
      if (field == name) return i;
    }
  }
  return kNoColumn;
}

}  // namespace

Document readCsv(const std::filesystem::path& path) {
  std::string contents = io_detail::readTextFile(path);
  if (contents.size() >= 3 && static_cast<unsigned char>(contents[0]) == 0xef &&
      static_cast<unsigned char>(contents[1]) == 0xbb &&
      static_cast<unsigned char>(contents[2]) == 0xbf) {
    contents.erase(0, 3);
  }

  std::istringstream input(contents);
  std::string line;
  std::size_t lineNumber = 0;
  std::size_t latitudeColumn = 0;
  std::size_t longitudeColumn = 1;
  std::size_t elevationColumn = 2;
  bool columnsKnown = false;
  std::vector<GeoPoint> points;

  while (std::getline(input, line)) {
    ++lineNumber;
    if (io_detail::trim(line).empty()) continue;
    const auto fields = splitCsvLine(line);
    if (!columnsKnown) {
      columnsKnown = true;
      if (isHeader(fields)) {
        latitudeColumn = findColumn(fields, {"lat", "latitude"});
        longitudeColumn = findColumn(fields, {"lon", "lng", "longitude"});
        elevationColumn = findColumn(fields, {"ele", "elevation", "alt", "altitude"});
        if (latitudeColumn == kNoColumn || longitudeColumn == kNoColumn) {
          throw std::runtime_error("CSV header must contain lat/latitude and lon/longitude");
        }
        continue;
      }
    }
    if (latitudeColumn >= fields.size() || longitudeColumn >= fields.size()) {
      throw std::runtime_error("missing coordinate at CSV line " + std::to_string(lineNumber));
    }
    GeoPoint point;
    point.latitudeDeg = parseNumber(fields[latitudeColumn], lineNumber, "latitude");
    point.longitudeDeg = parseNumber(fields[longitudeColumn], lineNumber, "longitude");
    if (point.latitudeDeg < -90.0 || point.latitudeDeg > 90.0 ||
        point.longitudeDeg < -180.0 || point.longitudeDeg > 180.0) {
      throw std::runtime_error("coordinate out of range at CSV line " + std::to_string(lineNumber));
    }
    if (elevationColumn != kNoColumn && elevationColumn < fields.size() &&
        !fields[elevationColumn].empty()) {
      point.elevation = parseNumber(fields[elevationColumn], lineNumber, "elevation");
    }
    points.push_back(point);
  }

  if (points.empty()) throw std::runtime_error("CSV contains no track points: " + path.string());
  Document document;
  document.routes.clear();
  Lane lane;
  lane.name = path.stem().string();
  lane.centerline = std::move(points);
  document.routes.push_back(std::move(lane));
  document.activeRoute = 0;
  document.filePath = path;
  recomputeDerived(document);
  return document;
}

void writeCsv(const Document& document, const std::filesystem::path& path) {
  Document outputDocument = document;
  recomputeDerived(outputDocument);
  const auto& points = outputDocument.lane().centerline;
  const bool hasElevation =
      std::any_of(points.begin(), points.end(),
                  [](const GeoPoint& point) { return point.elevation.has_value(); });
  const auto number = [](double value) { return value == 0.0 ? 0.0 : value; };

  std::ostringstream output;
  output << std::setprecision(std::numeric_limits<double>::max_digits10);
  output << "latitude,longitude,x,y,azimuth_deg";
  if (hasElevation) output << ",ele";
  output << '\n';
  for (const auto& point : points) {
    output << point.latitudeDeg << ',' << point.longitudeDeg << ','
           << number(point.x) << ',' << number(point.y) << ','
           << number(point.azimuthDeg);
    if (hasElevation) output << ',' << point.elevation.value_or(0.0);
    output << '\n';
  }
  io_detail::writeTextAtomic(path, output.str());
}

}  // namespace gme
