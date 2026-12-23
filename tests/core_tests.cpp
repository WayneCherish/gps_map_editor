#include "core/align.hpp"
#include "core/geo.hpp"
#include "core/geometry.hpp"
#include "core/guidance.hpp"
#include "core/history.hpp"
#include "io/csv_io.hpp"
#include "io/document_io.hpp"
#include "io/geojson_io.hpp"
#include "io/osm_io.hpp"
#include "io/yaml_io.hpp"

#include <pugixml.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

int failures = 0;

void check(bool condition, const std::string& description) {
  if (!condition) {
    ++failures;
    std::cerr << "FAIL: " << description << '\n';
  }
}

void checkNear(double actual, double expected, double tolerance,
               const std::string& description) {
  if (!(std::abs(actual - expected) <= tolerance)) {
    ++failures;
    std::cerr << "FAIL: " << description << " (actual " << actual << ", expected "
              << expected << ")\n";
  }
}

std::filesystem::path temporaryDirectory() {
  const auto directory = std::filesystem::temp_directory_path() /
                         ("gme_tests_" + std::to_string(std::rand()));
  std::filesystem::create_directories(directory);
  return directory;
}

gme::Document makeNorthDocument() {
  gme::Document document;
  document.origin = {31.15, 121.78, 0.0, true};
  for (int i = 0; i < 5; ++i) {
    gme::GeoPoint point;
    point.latitudeDeg = 31.15 + i * 0.00001;
    point.longitudeDeg = 121.78;
    document.lane().centerline.push_back(point);
  }
  gme::recomputeDerived(document);
  return document;
}

gme::GeoPoint pointAt(double x, double y) {
  gme::GeoPoint point;
  point.x = x;
  point.y = y;
  return point;
}

std::vector<std::string> splitFields(const std::string& line) {
  std::vector<std::string> fields;
  std::istringstream input(line);
  std::string field;
  while (std::getline(input, field, ',')) fields.push_back(field);
  return fields;
}

void testEnuRoundTrip() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  const gme::GeodeticPoint point{31.151234, 121.781234, 12.5};
  const gme::EnuPoint enu = gme::geodeticToEnu(point, origin);
  const gme::GeodeticPoint back = gme::enuToGeodetic(enu, origin);
  checkNear(back.latitudeDeg, point.latitudeDeg, 1e-9, "ENU round-trip latitude");
  checkNear(back.longitudeDeg, point.longitudeDeg, 1e-9, "ENU round-trip longitude");
  checkNear(back.elevation, point.elevation, 1e-3, "ENU round-trip elevation within 1 mm");
}

void testFirstPointIsOrigin() {
  gme::Document document = makeNorthDocument();
  checkNear(document.lane().centerline.front().x, 0.0, 1e-9, "first point x is zero");
  checkNear(document.lane().centerline.front().y, 0.0, 1e-9, "first point y is zero");
  check(document.lane().centerline.back().y > 1.0, "northward points have positive y");
}

void testAzimuth() {
  gme::Document document = makeNorthDocument();
  checkNear(document.lane().centerline[1].azimuthDeg, 0.0, 1e-6, "north azimuth");

  gme::Document east;
  east.origin = {31.15, 121.78, 0.0, true};
  for (int i = 0; i < 3; ++i) {
    gme::GeoPoint point;
    point.latitudeDeg = 31.15;
    point.longitudeDeg = 121.78 + i * 0.00001;
    east.lane().centerline.push_back(point);
  }
  gme::recomputeDerived(east);
  checkNear(east.lane().centerline[1].azimuthDeg, 90.0, 1e-3, "east azimuth");
}

void testGeometryAlgorithms() {
  const std::vector<gme::GeoPoint> points = {{0.0, 0.0, 0.0, 0.0, 0.0, std::nullopt, {}},
                                             {0.0, 0.0, 1.0, 0.0, 0.0, std::nullopt, {}},
                                             {0.0, 0.0, 1.0, 0.0, 0.0, std::nullopt, {}},
                                             {0.0, 0.0, 2.0, 0.0, 0.0, std::nullopt, {}},
                                             {0.0, 0.0, 2.0, 1.0, 0.0, std::nullopt, {}},
                                             {0.0, 0.0, 2.0, 2.0, 0.0, std::nullopt, {}}};
  const auto deduped = gme::removeDuplicatePoints(points, 1e-6);
  check(deduped.size() == 5, "duplicate removal");

  const auto resampled = gme::resampleByArcLength(deduped, 1.0);
  checkNear(gme::polylineLength(resampled), gme::polylineLength(deduped), 1e-9,
            "resampling preserves length");
  check(resampled.size() >= 5, "resampling retains spacing");
  checkNear(resampled.front().x, 0.0, 1e-12, "resampling keeps first point");
  checkNear(resampled.back().y, 2.0, 1e-12, "resampling keeps last point");

  const auto smoothed = gme::chaikin(points, 2);
  check(smoothed.front().x == points.front().x && smoothed.back().y == points.back().y,
        "Chaikin keeps endpoints");
  check(smoothed.size() > points.size(), "Chaikin subdivides");
}

void testStitchPolylines() {
  const std::vector<gme::GeoPoint> first = {pointAt(0.0, 0.0), pointAt(1.0, 0.0),
                                            pointAt(2.0, 0.0)};
  const std::vector<gme::GeoPoint> second = {pointAt(5.0, 0.0), pointAt(4.0, 0.0),
                                             pointAt(3.0, 0.0)};
  const auto stitched = gme::stitchPolylines(first, second);
  check(stitched.size() == 6, "stitch keeps all points");
  checkNear(stitched.front().x, 0.0, 1e-12, "stitch keeps first route direction");
  checkNear(stitched.back().x, 5.0, 1e-12, "stitch reverses second route toward first");
  for (std::size_t i = 1; i < stitched.size(); ++i) {
    check(stitched[i].x > stitched[i - 1].x, "stitched route is monotonic");
  }

  const std::vector<gme::GeoPoint> touching = {pointAt(2.0, 0.0), pointAt(3.0, 0.0)};
  const auto joined = gme::stitchPolylines(first, touching);
  check(joined.size() == 4, "stitch drops duplicated joint point");
  checkNear(joined.back().x, 3.0, 1e-12, "stitch ends at second route tail");
}

void testPointAttributes() {
  gme::GeoPoint point;
  check(!gme::hasPointAttribute(point, "stop"), "point starts without attributes");
  check(gme::togglePointAttribute(point, "stop"), "toggle adds attribute");
  check(gme::hasPointAttribute(point, "stop"), "attribute is present");
  check(!gme::togglePointAttribute(point, "stop"), "toggle removes attribute");
  check(!gme::hasPointAttribute(point, "stop"), "attribute is gone");

  gme::setPointAttribute(point, "gate", true);
  gme::setPointAttribute(point, "charge", true);
  check(point.attributes.size() == 2, "multiple attributes coexist");
  check(gme::normalizePointAttribute("LC-Start") == "lane_change_start",
        "attribute alias normalization");
  check(gme::isKnownPointAttribute("berth_wait"), "known attribute key");
}

void testHistory() {
  gme::Lane lane;
  lane.width = 3.0;
  gme::LaneHistory history(lane);
  lane.width = 4.0;
  history.push(lane);
  lane.width = 5.0;
  history.push(lane);
  check(history.current().width == 5.0, "history current");
  check(history.undo() && history.current().width == 4.0, "history undo");
  check(history.redo() && history.current().width == 5.0, "history redo");
  lane.width = 6.0;
  history.push(lane);
  check(!history.canRedo(), "new change clears redo");
}

void testOriginStableAfterDeletingFirstPoint() {
  gme::Document document = makeNorthDocument();
  const double secondX = document.lane().centerline[1].x;
  const double secondY = document.lane().centerline[1].y;
  document.lane().centerline.erase(document.lane().centerline.begin());
  gme::recomputeDerived(document);
  checkNear(document.lane().centerline.front().x, secondX, 1e-9,
            "origin stays fixed after deleting first point (x)");
  checkNear(document.lane().centerline.front().y, secondY, 1e-9,
            "origin stays fixed after deleting first point (y)");
}

void testFormatRoundTrips() {
  const std::filesystem::path directory = temporaryDirectory();
  gme::Document document = makeNorthDocument();
  document.lane().width = 3.25;
  document.lane().speedLimitKph = 25.0;
  document.lane().direction = gme::LaneDirection::Backward;

  const auto csvPath = directory / "track.csv";
  gme::writeCsv(document, csvPath);
  const gme::Document csv = gme::readCsv(csvPath);
  check(csv.lane().centerline.size() == document.lane().centerline.size(), "CSV point count");
  checkNear(csv.lane().centerline.back().latitudeDeg,
            document.lane().centerline.back().latitudeDeg, 1e-12, "CSV latitude precision");

  const auto geoJsonPath = directory / "map.geojson";
  gme::writeGeoJson(document, geoJsonPath);
  const gme::Document geoJson = gme::readGeoJson(geoJsonPath);
  check(geoJson.lane().centerline.size() == document.lane().centerline.size(),
        "GeoJSON point count");
  checkNear(geoJson.lane().width, 3.25, 1e-12, "GeoJSON width");
  checkNear(geoJson.lane().speedLimitKph, 25.0, 1e-12, "GeoJSON speed limit");
  check(geoJson.lane().direction == gme::LaneDirection::Backward, "GeoJSON direction");
  checkNear(geoJson.origin.latitudeDeg, document.origin.latitudeDeg, 1e-12,
            "GeoJSON origin latitude");

  const auto osmPath = directory / "lanelet2_map.osm";
  gme::writeOsm(document, osmPath);
  const gme::Document osm = gme::readOsm(osmPath);
  check(osm.lane().centerline.size() == document.lane().centerline.size(), "OSM point count");
  checkNear(osm.lane().centerline.back().latitudeDeg,
            document.lane().centerline.back().latitudeDeg, 1e-12, "OSM latitude precision");
  checkNear(osm.lane().width, 3.25, 1e-9, "OSM width");
  checkNear(osm.lane().speedLimitKph, 25.0, 1e-9, "OSM speed limit");
  check(std::filesystem::exists(directory / "map_projector_info.yaml"),
        "OSM projector metadata");
  check(gme::openDocument(geoJsonPath).lane().centerline.size() ==
            document.lane().centerline.size(),
        "openDocument dispatches GeoJSON");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

void testMultiRouteAttributesRoundTrip() {
  const std::filesystem::path directory = temporaryDirectory();
  gme::Document document;
  document.origin = {31.15, 121.78, 0.0, true};
  document.routes.clear();

  gme::Lane work;
  work.id = 7;
  work.name = "work";
  work.kind = "work";
  work.centerline = {pointAt(0.0, 0.0), pointAt(1.0, 0.0), pointAt(2.0, 0.0)};
  gme::setPointAttribute(work.centerline[1], "stop", true);
  gme::setPointAttribute(work.centerline[1], "gate", true);
  gme::setPointAttribute(work.centerline[2], "unload", true);

  gme::Lane charge;
  charge.id = 8;
  charge.name = "charge";
  charge.kind = "charge";
  charge.centerline = {pointAt(0.0, 1.0), pointAt(1.0, 1.0)};
  gme::setPointAttribute(charge.centerline[0], "charge", true);

  document.routes.push_back(work);
  document.routes.push_back(charge);
  document.activeRoute = 1;
  gme::recomputeDerived(document);

  const auto path = directory / "custom_map.geojson";
  gme::writeGeoJson(document, path);
  const gme::Document loaded = gme::readGeoJson(path);
  check(loaded.routes.size() == 2, "multi-route GeoJSON keeps routes");
  check(loaded.activeRoute == 1, "multi-route GeoJSON keeps active route");
  check(loaded.routes[0].name == "work" && loaded.routes[1].name == "charge",
        "route names survive round trip");
  check(loaded.routes[1].kind == "charge", "route kind survives round trip");
  check(loaded.routes[0].centerline.size() == 3, "route point count survives round trip");
  check(gme::hasPointAttribute(loaded.routes[0].centerline[1], "stop"),
        "stop attribute survives round trip");
  check(gme::hasPointAttribute(loaded.routes[0].centerline[1], "gate"),
        "stacked attribute survives round trip");
  check(gme::hasPointAttribute(loaded.routes[0].centerline[2], "unload"),
        "unload attribute survives round trip");
  check(gme::hasPointAttribute(loaded.routes[1].centerline[0], "charge"),
        "charge attribute survives round trip");

  const auto osmPath = directory / "multi_route.osm";
  gme::writeOsm(document, osmPath);
  pugi::xml_document xml;
  check(xml.load_file(osmPath.c_str()), "multi-route OSM parses");
  std::size_t laneletCount = 0;
  for (const auto relation : xml.child("osm").children("relation")) {
    for (const auto tag : relation.children("tag")) {
      if (std::string(tag.attribute("k").value()) == "type" &&
          std::string(tag.attribute("v").value()) == "lanelet") {
        ++laneletCount;
      }
    }
  }
  check(laneletCount == 2, "multi-route OSM exports one lanelet per route");
  const gme::Document osm = gme::readOsm(osmPath);
  check(osm.routes.size() == 1 && osm.routes.front().name == "work",
        "OSM reader selects the first lanelet and keeps its name");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

gme::GeoPoint geoFromMercator(double x, double y) {
  const gme::GeodeticPoint geodetic = gme::webMercatorToGeodetic({x, y});
  gme::GeoPoint point;
  point.latitudeDeg = geodetic.latitudeDeg;
  point.longitudeDeg = geodetic.longitudeDeg;
  return point;
}

void testAlignmentTransform() {
  constexpr double kPi = 3.14159265358979323846;
  const double scale = 2.0;
  const double rotation = 30.0 * kPi / 180.0;
  const double cosine = std::cos(rotation);
  const double sine = std::sin(rotation);
  const double translationX = 5000.0;
  const double translationY = 3000.0;
  const auto mapped = [&](double x, double y) {
    return std::pair<double, double>{
        scale * (cosine * x - sine * y) + translationX,
        scale * (sine * x + cosine * y) + translationY};
  };

  const std::pair<double, double> track[3] = {{0.0, 0.0}, {100.0, 0.0}, {0.0, 80.0}};
  std::vector<gme::AlignAnchor> anchors;
  for (int i = 0; i < 2; ++i) {
    gme::AlignAnchor anchor;
    anchor.track = geoFromMercator(track[i].first, track[i].second);
    const auto target = mapped(track[i].first, track[i].second);
    anchor.map = geoFromMercator(target.first, target.second);
    anchors.push_back(anchor);
  }

  const gme::Similarity solution = gme::solveSimilarity(anchors);
  check(solution.valid, "alignment solves from two anchors");
  checkNear(solution.scale, scale, 1e-6, "alignment scale");
  checkNear(solution.rotationRad, rotation, 1e-6, "alignment rotation");
  checkNear(solution.residualM, 0.0, 1e-3, "two-anchor alignment has no residual");

  gme::GeoPoint point = geoFromMercator(track[2].first, track[2].second);
  point.elevation = 12.5;
  gme::applySimilarity(solution, point);
  const auto expected = mapped(track[2].first, track[2].second);
  const gme::WebMercatorPoint actual =
      gme::geodeticToWebMercator({point.latitudeDeg, point.longitudeDeg, 0.0});
  checkNear(actual.x, expected.first, 1e-3, "applied point x");
  checkNear(actual.y, expected.second, 1e-3, "applied point y");
  check(point.elevation && std::abs(*point.elevation - 12.5) < 1e-12,
        "alignment preserves elevation");

  // A third anchor that misses by 1 m exercises the residual report.
  gme::AlignAnchor third;
  third.track = geoFromMercator(track[2].first, track[2].second);
  third.map = geoFromMercator(expected.first + 1.0, expected.second);
  anchors.push_back(third);
  const gme::Similarity fitted = gme::solveSimilarity(anchors);
  check(fitted.valid, "three anchors solve");
  check(fitted.residualM > 0.1 && fitted.residualM < 2.0,
        "third anchor residual is reported");

  std::vector<gme::AlignAnchor> degenerate(2);
  degenerate[0].track = degenerate[1].track = geoFromMercator(0.0, 0.0);
  degenerate[0].map = geoFromMercator(10.0, 10.0);
  degenerate[1].map = geoFromMercator(20.0, 20.0);
  check(!gme::solveSimilarity(degenerate).valid, "coincident track anchors rejected");
  check(!gme::solveSimilarity({}).valid, "empty anchor list rejected");
}

void testUploadedSample() {
  const std::filesystem::path sample =
      "/home/wayne/.trae-cn/attachments/772d226e-d6d0-48fd-bbc9-ae4fb68dd664_312_cargo_01.csv";
  if (!std::filesystem::exists(sample)) {
    std::cout << "uploaded sample not found, skipping\n";
    return;
  }
  const gme::Document document = gme::openDocument(sample);
  check(document.lane().centerline.size() == 1100, "uploaded sample has 1100 points");
  checkNear(gme::polylineLength(document.lane().centerline), 549.34, 0.2,
            "uploaded sample length");
  checkNear(document.lane().centerline.front().x, 0.0, 1e-9, "sample first x is zero");
  checkNear(document.lane().centerline.front().y, 0.0, 1e-9, "sample first y is zero");
  check(document.origin.valid, "sample origin valid");
}

gme::GeoPoint enuPoint(double x, double y, const gme::LocalOrigin& origin) {
  const gme::EnuConverter converter(origin);
  const gme::GeodeticPoint geo = converter.toGeodetic({x, y, 0.0});
  gme::GeoPoint point;
  point.x = x;
  point.y = y;
  point.latitudeDeg = geo.latitudeDeg;
  point.longitudeDeg = geo.longitudeDeg;
  return point;
}

void testYamlRoundTrip() {
  const std::filesystem::path directory = temporaryDirectory();
  gme::Document document;
  document.name = "round_trip";
  document.origin = {31.2304, 121.4737, 4.0, true};
  document.routes.clear();

  gme::Lane forward;
  forward.name = "main_lane";
  forward.kind = "work";
  forward.speedLimitKph = 3.0 * 3.6;
  forward.direction = gme::LaneDirection::Forward;
  forward.centerline = {enuPoint(0.0, 0.0, document.origin),
                        enuPoint(30.0, 0.0, document.origin)};

  gme::Lane reverse;
  reverse.name = "reverse_parking";
  reverse.speedLimitKph = 0.5 * 3.6;
  reverse.direction = gme::LaneDirection::Backward;
  reverse.centerline = {enuPoint(30.0, 0.0, document.origin),
                        enuPoint(30.0, 8.0, document.origin)};

  document.routes.push_back(forward);
  document.routes.push_back(reverse);
  document.activeRoute = 0;

  gme::Poi localPoi;
  localPoi.id = "gate_left_in";
  localPoi.type = "gate_wait";
  localPoi.frame = "local";
  localPoi.segmentId = "main_lane";
  localPoi.x = 26.0;
  localPoi.y = 0.0;
  localPoi.gateId = "left";
  localPoi.note = "main lane gate";
  document.pois.push_back(localPoi);

  gme::Poi geoPoi;
  geoPoi.id = "parking_start";
  geoPoi.type = "parking";
  geoPoi.frame = "geo";
  geoPoi.latitudeDeg = 31.2304;
  geoPoi.longitudeDeg = 121.4737;
  geoPoi.yawDeg = 90.0;
  document.pois.push_back(geoPoi);

  gme::recomputeDerived(document);

  const auto path = directory / "map.yaml";
  gme::writeYaml(document, path);
  const gme::Document loaded = gme::readYaml(path);

  check(loaded.routes.size() == 2, "YAML round-trip keeps two segments");
  check(loaded.routes[0].name == "main_lane", "YAML segment id -> lane name");
  check(loaded.routes[1].name == "reverse_parking", "YAML second segment id");
  check(loaded.routes[0].direction == gme::LaneDirection::Forward, "YAML forward direction");
  check(loaded.routes[1].direction == gme::LaneDirection::Backward, "YAML reverse direction");
  checkNear(loaded.routes[0].speedLimitKph, 3.0 * 3.6, 1e-9, "YAML speed mps->kph");
  checkNear(loaded.routes[1].speedLimitKph, 0.5 * 3.6, 1e-9, "YAML reverse speed mps->kph");
  check(loaded.routes[0].centerline.size() == 2, "YAML point count");
  checkNear(loaded.routes[0].centerline[1].x, 30.0, 1e-6, "YAML point x precision");
  checkNear(loaded.routes[0].centerline[1].y, 0.0, 1e-6, "YAML point y precision");
  checkNear(loaded.origin.latitudeDeg, 31.2304, 1e-12, "YAML origin lat");
  checkNear(loaded.origin.longitudeDeg, 121.4737, 1e-12, "YAML origin lon");
  check(loaded.pois.size() == 2, "YAML keeps POIs");
  check(loaded.pois[0].id == "gate_left_in" && loaded.pois[0].type == "gate_wait",
        "YAML POI id/type");
  check(loaded.pois[0].frame == "local" && loaded.pois[0].segmentId == "main_lane",
        "YAML POI frame/segment_id");
  checkNear(loaded.pois[0].x, 26.0, 1e-6, "YAML POI local x");
  check(loaded.pois[0].gateId && *loaded.pois[0].gateId == "left", "YAML POI gate_id");
  check(loaded.pois[0].note && *loaded.pois[0].note == "main lane gate", "YAML POI note");
  check(loaded.pois[1].frame == "geo", "YAML geo POI frame");
  checkNear(loaded.pois[1].latitudeDeg, 31.2304, 1e-9, "YAML geo POI lat");
  check(loaded.pois[1].yawDeg && std::abs(*loaded.pois[1].yawDeg - 90.0) < 1e-9,
        "YAML POI yaw_deg");
  check(gme::openDocument(path).routes.size() == 2, "openDocument dispatches YAML");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

void testYamlProjectMetadata() {
  const std::filesystem::path directory = temporaryDirectory();
  gme::Document document;
  document.name = "yard_project";
  document.origin = {31.2304, 121.4737, 4.0, true};
  document.project.id = "cargo_yard";
  document.project.name = "cargo yard";
  document.project.createdAt = "2026-12-11T06:00:00Z";
  document.project.description = "shared tile map for yard tracks";
  document.basemap.source = "file:///data/tiles/{z}/{x}/{y}.png";
  document.basemap.centerLatitudeDeg = 31.2309;
  document.basemap.centerLongitudeDeg = 121.4741;
  document.basemap.zoom = 16.75;
  document.basemap.bbox = std::array<double, 4>{121.470, 31.228, 121.478, 31.234};
  document.basemap.valid = true;

  gme::Lane raw;
  raw.name = "track_a";
  raw.kind = "work";
  raw.status = "raw";
  raw.sourcePath = "/data/track_a.csv";
  raw.sourceFormat = "csv";
  raw.importedAt = "2026-12-11T05:30:00Z";
  raw.centerline = {enuPoint(0.0, 0.0, document.origin),
                    enuPoint(10.0, 0.0, document.origin)};
  raw.alignment.applied = true;
  raw.alignment.scale = 1.25;
  raw.alignment.rotationDeg = 12.5;
  raw.alignment.residualM = 0.75;
  raw.alignment.appliedAt = "2026-12-11T05:45:00Z";
  gme::AlignAnchor anchorA;
  anchorA.track = enuPoint(0.0, 0.0, document.origin);
  anchorA.map = enuPoint(100.0, 200.0, document.origin);
  gme::AlignAnchor anchorB;
  anchorB.track = enuPoint(10.0, 0.0, document.origin);
  anchorB.map = enuPoint(110.0, 200.0, document.origin);
  raw.alignment.anchors = {anchorA, anchorB};

  gme::Lane finished;
  finished.name = "track_b";
  finished.kind = "charge";
  finished.status = "final";
  finished.centerline = {enuPoint(0.0, 0.0, document.origin),
                         enuPoint(0.0, 10.0, document.origin)};

  document.routes = {raw, finished};

  gme::Poi shared;
  shared.id = "shared_gate";
  shared.type = "gate_wait";
  shared.frame = "local";
  shared.x = 5.0;
  shared.y = 0.0;
  document.pois.push_back(shared);

  gme::Poi trackPoi;
  trackPoi.id = "track_b_stop";
  trackPoi.type = "parking";
  trackPoi.frame = "local";
  trackPoi.x = 0.0;
  trackPoi.y = 5.0;
  trackPoi.scope = "track";
  trackPoi.trackId = "track_b";
  document.pois.push_back(trackPoi);

  gme::recomputeDerived(document);
  const auto path = directory / "project.yaml";
  gme::writeYaml(document, path);
  const gme::Document loaded = gme::readYaml(path);

  check(loaded.project.id == "cargo_yard", "YAML project id");
  check(loaded.project.name == "cargo yard", "YAML project name");
  check(loaded.project.createdAt == "2026-12-11T06:00:00Z", "YAML project created_at");
  check(loaded.project.description == "shared tile map for yard tracks",
        "YAML project description");
  check(loaded.basemap.valid, "YAML basemap view restored");
  check(loaded.basemap.source == "file:///data/tiles/{z}/{x}/{y}.png",
        "YAML basemap source");
  checkNear(loaded.basemap.centerLatitudeDeg, 31.2309, 1e-9, "YAML basemap center lat");
  checkNear(loaded.basemap.centerLongitudeDeg, 121.4741, 1e-9, "YAML basemap center lon");
  checkNear(loaded.basemap.zoom, 16.75, 1e-9, "YAML basemap zoom");
  check(loaded.basemap.bbox.has_value(), "YAML basemap bbox kept");
  if (loaded.basemap.bbox) {
    checkNear((*loaded.basemap.bbox)[0], 121.470, 1e-9, "YAML bbox min lon");
    checkNear((*loaded.basemap.bbox)[3], 31.234, 1e-9, "YAML bbox max lat");
  }

  check(loaded.routes.size() == 2, "YAML project keeps both tracks");
  check(loaded.routes[0].id == 1 && loaded.routes[1].id == 2,
        "YAML segments get unique track ids");
  check(loaded.routes[0].status == "raw", "YAML raw track status");
  check(loaded.routes[1].status == "final", "YAML final track status");
  check(loaded.routes[1].kind == "charge", "YAML track kind");
  check(loaded.routes[0].sourceFormat == "csv" &&
            loaded.routes[0].sourcePath == "/data/track_a.csv",
        "YAML track source path/format");
  check(loaded.routes[0].importedAt == "2026-12-11T05:30:00Z",
        "YAML track imported_at");
  check(loaded.routes[0].alignment.applied, "YAML alignment applied flag");
  checkNear(loaded.routes[0].alignment.scale, 1.25, 1e-9, "YAML alignment scale");
  checkNear(loaded.routes[0].alignment.rotationDeg, 12.5, 1e-9,
            "YAML alignment rotation");
  checkNear(loaded.routes[0].alignment.residualM, 0.75, 1e-9,
            "YAML alignment residual");
  check(loaded.routes[0].alignment.appliedAt == "2026-12-11T05:45:00Z",
        "YAML alignment applied_at");
  check(loaded.routes[0].alignment.anchors.size() == 2, "YAML alignment anchors");
  if (loaded.routes[0].alignment.anchors.size() == 2) {
    checkNear(loaded.routes[0].alignment.anchors[1].map.x, 110.0, 1e-6,
              "YAML alignment map anchor x");
  }
  check(!loaded.routes[1].alignment.applied, "YAML keeps unaligned track clean");

  check(loaded.pois[0].scope == "project", "YAML shared POI scope");
  check(loaded.pois[1].scope == "track" && loaded.pois[1].trackId == "track_b",
        "YAML track-private POI scope/track_id");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

void testHdmapRoundTrip() {
  const std::filesystem::path directory = temporaryDirectory();
  gme::Document document;
  document.name = "hdmap_test";
  document.sceneId = "test_scene_001";
  document.checksum = "sha256:abcdef1234567890";
  document.origin = {31.2304, 121.4737, 4.0, true};

  gme::Lane lane;
  lane.name = "test_lane";
  lane.centerline = {enuPoint(0.0, 0.0, document.origin),
                     enuPoint(10.0, 0.0, document.origin)};
  document.routes = {lane};
  gme::recomputeDerived(document);

  // Write as .hdmap
  const auto hdmapPath = directory / "test.hdmap";
  gme::writeYaml(document, hdmapPath);
  const gme::Document loaded = gme::readYaml(hdmapPath);

  check(loaded.sceneId == "test_scene_001", "hdmap scene_id preserved");
  check(loaded.checksum == "sha256:abcdef1234567890", "hdmap checksum preserved");
  check(loaded.routes.size() == 1, "hdmap keeps routes");
  check(loaded.routes[0].centerline.size() == 2, "hdmap keeps points");

  // Write as .yaml (legacy format) — should NOT include hdmap metadata
  const auto yamlPath = directory / "test.yaml";
  gme::writeYaml(document, yamlPath);
  const gme::Document yamlLoaded = gme::readYaml(yamlPath);
  check(yamlLoaded.sceneId.empty(), "yaml does not write scene_id");
  check(yamlLoaded.checksum.empty(), "yaml does not write checksum");

  // openDocument dispatches .hdmap
  const gme::Document opened = gme::openDocument(hdmapPath);
  check(opened.sceneId == "test_scene_001", "openDocument dispatches hdmap");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

void testLoadRtkSampleYaml() {
  const std::filesystem::path mapsDir =
      "/home/wayne/.cache/awtest/ws/autoware/src/local-rtk/rtk_demos/maps";
  const std::filesystem::path example = mapsDir / "example_waypoints.yaml";
  const std::filesystem::path demo = mapsDir / "demo_waypoints.yaml";
  if (!std::filesystem::exists(example)) {
    std::cout << "rtk_demos example YAML not found, skipping\n";
    return;
  }

  const gme::Document exampleDoc = gme::openDocument(example);
  check(exampleDoc.origin.valid, "example YAML origin valid");
  check(exampleDoc.routes.size() == 3, "example YAML has 3 segments");
  check(exampleDoc.pois.size() == 3, "example YAML has 3 POIs");
  check(exampleDoc.routes[0].status == "raw", "missing status defaults to raw");
  check(exampleDoc.pois[0].scope == "project", "missing POI scope defaults to project");
  check(exampleDoc.basemap.source.empty() && !exampleDoc.basemap.valid,
        "missing basemap stays empty");
  check(exampleDoc.routes[2].direction == gme::LaneDirection::Backward,
        "example YAML reverse segment maps to Backward");
  checkNear(exampleDoc.routes[1].speedLimitKph, 3.0 * 3.6, 1e-9,
            "example YAML main_lane speed mps->kph");
  checkNear(exampleDoc.pois[0].x, 0.0, 1e-6, "example geo POI at origin -> x 0");
  checkNear(exampleDoc.pois[0].y, 0.0, 1e-6, "example geo POI at origin -> y 0");

  const std::filesystem::path directory = temporaryDirectory();
  const auto out = directory / "example_out.yaml";
  gme::writeYaml(exampleDoc, out);
  const gme::Document reloaded = gme::readYaml(out);
  check(reloaded.routes.size() == 3, "example YAML re-save keeps segments");
  check(reloaded.pois.size() == 3, "example YAML re-save keeps POIs");
  checkNear(reloaded.routes[0].centerline.back().x,
            exampleDoc.routes[0].centerline.back().x, 1e-6,
            "example YAML re-save point x precision");

  if (std::filesystem::exists(demo)) {
    const gme::Document demoDoc = gme::openDocument(demo);
    check(demoDoc.origin.valid, "demo YAML origin valid");
    check(!demoDoc.routes.empty(), "demo YAML has segments");
    check(!demoDoc.pois.empty(), "demo YAML has POIs");
    check(demoDoc.routes[0].centerline.size() > 2, "demo YAML block points parsed");
    checkNear(demoDoc.routes[0].centerline.front().x, 3875.0, 1e-6,
              "demo YAML first point x");
    const auto demoOut = directory / "demo_out.yaml";
    gme::writeYaml(demoDoc, demoOut);
    const gme::Document demoReloaded = gme::readYaml(demoOut);
    check(demoReloaded.routes.size() == demoDoc.routes.size(),
          "demo YAML re-save keeps segment count");
    checkNear(demoReloaded.routes[0].centerline.front().x, 3875.0, 1e-6,
              "demo YAML re-save first point x");
  }

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

// Builds a lane from ENU coordinates so the tests do not depend on the
// projection precision of hand-written lat/lon values.
gme::Lane laneFromEnu(const std::vector<std::pair<double, double>>& enu,
                      const gme::LocalOrigin& origin) {
  gme::Lane lane;
  for (const auto& coordinate : enu) {
    const gme::GeodeticPoint geo = gme::enuToGeodetic({coordinate.first, coordinate.second, 0.0},
                                                      origin);
    gme::GeoPoint point;
    point.latitudeDeg = geo.latitudeDeg;
    point.longitudeDeg = geo.longitudeDeg;
    lane.centerline.push_back(point);
  }
  return lane;
}

gme::Document documentFromLane(const gme::Lane& lane, const gme::LocalOrigin& origin) {
  gme::Document document;
  document.origin = origin;
  document.routes.push_back(lane);
  gme::recomputeDerived(document);
  return document;
}

void testGuidanceStraight() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  std::vector<std::pair<double, double>> enu;
  for (int i = 0; i <= 100; ++i) enu.emplace_back(0.0, i * 0.2);  // 0..20 m north
  gme::Lane lane = laneFromEnu(enu, origin);
  lane.speedLimitKph = 30.0;
  const gme::Document document = documentFromLane(lane, origin);
  const gme::Lane& result = document.routes.front();

  check(result.guidance.size() == result.centerline.size(),
        "guidance has one entry per point");
  checkNear(result.guidance[50].headingDeg, 0.0, 1e-6, "straight north heading");
  checkNear(result.guidance[50].nextHeadingDeg, 0.0, 1e-6, "next-point connector heading");
  check(result.guidance.front().role == gme::PointRole::Start, "first point is start");
  check(result.guidance.back().role == gme::PointRole::End, "last point is end");
  check(result.guidance[50].role == gme::PointRole::Middle, "middle point role");

  check(result.guidance[50].curvatureValid, "middle point has a curvature fit");
  checkNear(result.guidance[50].curvature1pm, 0.0, 1e-9, "straight curvature is zero");
  checkNear(result.guidance[50].curvatureSpanM, 4.0, 0.25, "curvature span near 4 m");
  check(!result.guidance[50].hasCurvatureSpeed,
        "straight track has no curvature speed restriction");
  checkNear(result.guidance[50].speedLimitKph, 30.0, 1e-9,
            "straight track keeps the track speed limit");
  check(!result.guidance.front().curvatureValid,
        "first point cannot fit a curvature");
  check(!result.guidance.back().curvatureValid, "last point cannot fit a curvature");
  check(!result.guidance[5].curvatureValid, "point too close to the start is invalid");

  check(result.guidance.front().hasLookahead, "start point has a lookahead point");
  checkNear(result.guidance.front().lookaheadDistanceM, 10.0, 1e-6,
            "lookahead is 10 m ahead");
  checkNear(result.guidance.front().lookahead.y, 10.0, 1e-6, "lookahead point y");
  checkNear(result.guidance.front().lookaheadHeadingDeg, 0.0, 1e-6,
            "lookahead heading north");
  check(!result.guidance.back().hasLookahead, "last point has no lookahead");
}

void testGuidanceCurvatureArc() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  const double radius = 50.0;
  std::vector<std::pair<double, double>> enu;
  const double step = 0.2 / radius;
  for (double angle = 0.0; angle <= 3.14159265358979323846 + 1e-12; angle += step) {
    enu.emplace_back(radius * std::cos(angle), radius * std::sin(angle));
  }
  gme::Lane lane = laneFromEnu(enu, origin);
  lane.speedLimitKph = 30.0;
  gme::Document document = documentFromLane(lane, origin);
  const gme::Lane& result = document.routes.front();
  const std::size_t middle = result.guidance.size() / 2;

  check(result.guidance[middle].curvatureValid, "arc point has a curvature fit");
  checkNear(result.guidance[middle].curvature1pm, 1.0 / radius, 1e-5,
            "3-point curvature matches 1/R");
  check(result.guidance[middle].curvature1pm > 0.0, "left turn has positive curvature");
  check(result.guidance[middle].hasCurvatureSpeed, "arc has a curvature speed limit");
  checkNear(result.guidance[middle].curvatureSpeedKph,
            std::sqrt(1.0 * radius) * 3.6, 0.05, "curvature speed limit sqrt(a*R)");
  checkNear(result.guidance[middle].speedLimitKph, std::sqrt(radius) * 3.6, 0.05,
            "combined limit picks the curvature restriction");
  check(result.guidance[middle].speedLimitKph < result.guidance[middle].maxSpeedKph,
        "curvature limit is below the track limit");

  // Lateral acceleration is adjustable: 4 m/s2 doubles the curvature limit.
  document.guidanceOptions.maxLateralAccelerationMps2 = 4.0;
  gme::recomputeDerived(document);
  checkNear(document.routes.front().guidance[middle].curvatureSpeedKph,
            std::sqrt(4.0 * radius) * 3.6, 0.05, "lat_acc option doubles the limit");
  document.guidanceOptions.maxLateralAccelerationMps2 = 0.5;
  gme::recomputeDerived(document);
  checkNear(document.routes.front().guidance[middle].curvatureSpeedKph,
            std::sqrt(0.5 * radius) * 3.6, 0.05, "lat_acc option halves the limit");
}

void testGuidanceReverseAndControlFrame() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  std::vector<std::pair<double, double>> enu;
  for (int i = 0; i <= 60; ++i) enu.emplace_back(0.0, i * 0.2);  // 0..12 m north
  gme::Lane lane = laneFromEnu(enu, origin);
  lane.direction = gme::LaneDirection::Backward;
  const gme::Document document = documentFromLane(lane, origin);
  const gme::Lane& result = document.routes.front();

  check(result.guidance[30].reverse, "reverse lane marks its points");
  checkNear(result.guidance[30].headingDeg, 180.0, 1e-6,
            "reverse lane heading is flipped 180 deg");
  checkNear(result.guidance[30].nextHeadingDeg, 0.0, 1e-6,
            "next-point connector stays geometric");

  const gme::ControlFrame frame = gme::makeControlFrame(result);
  check(frame.valid, "control frame is valid");
  checkNear(frame.headingDeg, 180.0, 1e-6, "reverse control frame heading");
  const gme::FramePoint forwardPoint =
      gme::toControlFrame(frame, result.centerline[25]);  // 5 m north of the start
  checkNear(forwardPoint.x, -5.0, 1e-6, "reverse control frame x points backwards");
  checkNear(forwardPoint.y, 0.0, 1e-6, "reverse control frame y (no lateral offset)");

  gme::Lane east = laneFromEnu({{0.0, 0.0}, {10.0, 0.0}}, origin);
  const gme::Document eastDocument = documentFromLane(east, origin);
  const gme::ControlFrame eastFrame = gme::makeControlFrame(eastDocument.routes.front());
  checkNear(eastFrame.headingDeg, 90.0, 1e-6, "east lane control frame heading");
  const gme::FramePoint eastPoint = gme::toControlFrame(
      eastFrame, eastDocument.routes.front().centerline[1]);
  checkNear(eastPoint.x, 10.0, 1e-6, "east control frame forward");
  checkNear(eastPoint.y, 0.0, 1e-6, "east control frame left");
}

void testGuidanceCsvColumns() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  std::vector<std::pair<double, double>> enu;
  for (int i = 0; i <= 40; ++i) enu.emplace_back(0.0, i * 0.2);
  gme::Lane lane = laneFromEnu(enu, origin);
  lane.speedLimitKph = 25.0;
  const gme::Document document = documentFromLane(lane, origin);

  const std::filesystem::path directory = temporaryDirectory();
  const auto path = directory / "guidance.csv";
  gme::writeCsv(document, path);

  std::vector<std::string> lines;
  {
    std::ifstream input(path);
    std::string line;
    while (std::getline(input, line)) {
      if (!line.empty()) lines.push_back(line);
    }
  }
  check(!lines.empty(), "guidance CSV is written");
  if (!lines.empty()) {
    const auto header = splitFields(lines.front());
    const auto headerIndex = [&header](const std::string& name) {
      for (std::size_t i = 0; i < header.size(); ++i) {
        if (header[i] == name) return static_cast<int>(i);
      }
      return -1;
    };
    check(headerIndex("heading_deg") >= 0, "CSV has heading_deg");
    check(headerIndex("next_heading_deg") >= 0, "CSV has next_heading_deg");
    check(headerIndex("lookahead_distance_m") >= 0, "CSV has lookahead_distance_m");
    check(headerIndex("curvature_1pm") >= 0, "CSV has curvature_1pm");
    check(headerIndex("curvature_valid") >= 0, "CSV has curvature_valid");
    check(headerIndex("curvature_speed_kph") >= 0, "CSV has curvature_speed_kph");
    check(headerIndex("max_speed_kph") >= 0, "CSV has max_speed_kph");
    check(headerIndex("speed_limit_kph") >= 0, "CSV has speed_limit_kph");
    check(headerIndex("ctrl_x") >= 0, "CSV has ctrl_x");
    check(headerIndex("reverse") >= 0, "CSV has reverse");
    check(headerIndex("point_role") >= 0, "CSV has point_role");

    const int roleColumn = headerIndex("point_role");
    const int validColumn = headerIndex("curvature_valid");
    const auto first = splitFields(lines[1]);
    const auto last = splitFields(lines.back());
    check(first.size() == header.size(), "first CSV row matches the header width");
    check(last.size() == header.size(), "last CSV row matches the header width");
    check(roleColumn >= 0 && static_cast<std::size_t>(roleColumn) < first.size() &&
              first[static_cast<std::size_t>(roleColumn)] == "start",
          "CSV marks the first point as start");
    check(roleColumn >= 0 && static_cast<std::size_t>(roleColumn) < last.size() &&
              last[static_cast<std::size_t>(roleColumn)] == "end",
          "CSV marks the last point as end");
    check(validColumn >= 0 && static_cast<std::size_t>(validColumn) < first.size() &&
              first[static_cast<std::size_t>(validColumn)] == "0",
          "CSV marks the first point curvature as invalid");
    const auto middle = splitFields(lines[lines.size() / 2]);
    check(validColumn >= 0 && static_cast<std::size_t>(validColumn) < middle.size() &&
              middle[static_cast<std::size_t>(validColumn)] == "1",
          "CSV marks a middle point curvature as valid");
  }

  // Reverse lanes must carry the flag in every row so downstream consumers can
  // flip control conventions without guessing.
  gme::Lane reverse = lane;
  reverse.direction = gme::LaneDirection::Backward;
  const gme::Document reverseDocument = documentFromLane(reverse, origin);
  const auto reversePath = directory / "guidance_reverse.csv";
  gme::writeCsv(reverseDocument, reversePath);
  std::string reverseHeader;
  std::string reverseRow;
  {
    std::ifstream input(reversePath);
    std::getline(input, reverseHeader);
    std::getline(input, reverseRow);
  }
  const auto reverseHeaderFields = splitFields(reverseHeader);
  int reverseColumn = -1;
  for (std::size_t i = 0; i < reverseHeaderFields.size(); ++i) {
    if (reverseHeaderFields[i] == "reverse") reverseColumn = static_cast<int>(i);
  }
  const auto reverseFields = splitFields(reverseRow);
  check(reverseColumn >= 0 &&
            static_cast<std::size_t>(reverseColumn) < reverseFields.size() &&
            reverseFields[static_cast<std::size_t>(reverseColumn)] == "1",
        "CSV marks reverse points");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

void testGuidanceOptions() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  std::vector<std::pair<double, double>> enu;
  for (int i = 0; i <= 100; ++i) enu.emplace_back(0.0, i * 0.2);
  gme::Lane lane = laneFromEnu(enu, origin);
  lane.speedLimitKph = 30.0;
  gme::Document document = documentFromLane(lane, origin);

  checkNear(document.routes.front().guidance.front().lookaheadDistanceM, 10.0, 1e-6,
            "default lookahead is 10 m");
  checkNear(document.routes.front().guidance[50].curvatureSpanM, 4.0, 0.25,
            "default curve span is 4 m");

  document.guidanceOptions.lookaheadM = 5.0;
  document.guidanceOptions.curvatureHalfSpanM = 8.0;
  gme::recomputeDerived(document);
  const gme::Lane& tuned = document.routes.front();
  checkNear(tuned.guidance.front().lookaheadDistanceM, 5.0, 1e-6,
            "lookahead option reaches the guidance");
  checkNear(tuned.guidance[50].curvatureSpanM, 8.0, 0.25,
            "curve span option reaches the guidance");
  check(tuned.guidance[50].curvatureValid, "tuned span still produces a fit");

  const std::filesystem::path directory = temporaryDirectory();
  const auto path = directory / "tuned.csv";
  gme::writeCsv(document, path);
  std::string header;
  std::string firstRow;
  {
    std::ifstream input(path);
    std::getline(input, header);
    std::getline(input, firstRow);
  }
  const auto headerFields = splitFields(header);
  const auto rowFields = splitFields(firstRow);
  int lookaheadColumn = -1;
  for (std::size_t i = 0; i < headerFields.size(); ++i) {
    if (headerFields[i] == "lookahead_distance_m") lookaheadColumn = static_cast<int>(i);
  }
  check(lookaheadColumn >= 0 &&
            static_cast<std::size_t>(lookaheadColumn) < rowFields.size() &&
            rowFields[static_cast<std::size_t>(lookaheadColumn)] == "5.000",
        "CSV export uses the tuned lookahead");

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

void testGuidanceSpeedLimits() {
  const gme::LocalOrigin origin{31.15, 121.78, 0.0, true};
  std::vector<std::pair<double, double>> enu;
  for (int i = 0; i <= 100; ++i) enu.emplace_back(0.0, i * 0.2);
  gme::Lane lane = laneFromEnu(enu, origin);
  lane.speedLimitKph = 30.0;
  gme::Document document = documentFromLane(lane, origin);

  // Operator limits are inputs: they must survive every recompute.
  gme::Lane& route = document.routes.front();
  route.guidance[10].hasSourceLimit = true;
  route.guidance[10].sourceLimitKph = 8.0;
  route.guidance[20].hasMaxOverride = true;
  route.guidance[20].maxSpeedKph = 12.0;
  gme::recomputeDerived(document);

  const gme::PointGuidance& originPoint = document.routes.front().guidance[10];
  check(originPoint.hasSourceLimit, "origin limit survives a recompute");
  checkNear(originPoint.sourceLimitKph, 8.0, 1e-9, "origin limit keeps its value");
  checkNear(originPoint.speedLimitKph, 8.0, 1e-9,
            "effective limit uses the origin limit");
  checkNear(originPoint.maxSpeedKph, 30.0, 1e-9,
            "origin limit does not change the point cap");

  const gme::PointGuidance& capPoint = document.routes.front().guidance[20];
  check(capPoint.hasMaxOverride, "point cap survives a recompute");
  checkNear(capPoint.maxSpeedKph, 12.0, 1e-9, "point cap keeps its value");
  checkNear(capPoint.speedLimitKph, 12.0, 1e-9,
            "effective limit uses the point cap");

  // Raising the track limit moves every point that has no cap of its own.
  document.routes.front().speedLimitKph = 45.0;
  gme::recomputeDerived(document);
  checkNear(document.routes.front().guidance[50].maxSpeedKph, 45.0, 1e-9,
            "track limit change reaches inherited points");
  checkNear(document.routes.front().guidance[20].maxSpeedKph, 12.0, 1e-9,
            "point cap still wins after a track limit change");

  const std::filesystem::path directory = temporaryDirectory();
  const auto path = directory / "limits.yaml";
  gme::writeYaml(document, path);
  const gme::Document loaded = gme::readYaml(path);
  check(loaded.routes.size() == 1, "limits YAML keeps the segment");
  if (loaded.routes.size() == 1) {
    const gme::Lane& reloaded = loaded.routes.front();
    check(reloaded.centerline.size() == 101, "limits YAML keeps every point");
    check(reloaded.guidance.size() == reloaded.centerline.size(),
          "limits YAML rebuilds one guidance per point");
    check(reloaded.guidance[10].hasSourceLimit, "YAML keeps the origin limit");
    checkNear(reloaded.guidance[10].sourceLimitKph, 8.0, 1e-6,
              "YAML origin limit value");
    checkNear(reloaded.guidance[10].speedLimitKph, 8.0, 1e-6,
              "YAML effective limit uses the origin limit");
    check(reloaded.guidance[20].hasMaxOverride, "YAML keeps the point cap");
    checkNear(reloaded.guidance[20].maxSpeedKph, 12.0, 1e-6, "YAML point cap value");
    check(!reloaded.guidance[30].hasMaxOverride,
          "YAML inherited points carry no point cap");
    checkNear(reloaded.guidance[30].maxSpeedKph, reloaded.speedLimitKph, 1e-9,
              "YAML inherited points follow the segment limit");
  }

  std::string text;
  {
    std::ifstream input(path);
    text.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
  }
  for (const char* column : {"guidance_params", "azimuth_deg", "heading_deg",
                             "curvature_1pm", "curvature_valid", "curvature_span_m",
                             "spd_lim_curv", "spd_lim_origin", "spd_lim_max",
                             "spd_lim_effective", "lookahead_distance_m"}) {
    check(text.find(column) != std::string::npos,
          std::string("YAML writes the ") + column + " column");
  }

  // A hand-edited block whose arrays do not match the point count is ignored
  // instead of failing the load.
  const auto brokenPath = directory / "guidance_mismatch.yaml";
  {
    std::ofstream output(brokenPath);
    output << "format_version: \"1.0\"\n"
              "name: mismatch\n"
              "projection:\n"
              "  type: enu\n"
              "  origin:\n"
              "    latitude: 31.15\n"
              "    longitude: 121.78\n"
              "    altitude: 0\n"
              "segments:\n"
              "  - id: short\n"
              "    speed_limit_mps: 8.333333333\n"
              "    frame: local\n"
              "    points:\n"
              "      - {x: 0.0, y: 0.0}\n"
              "      - {x: 0.0, y: 1.0}\n"
              "    guidance:\n"
              "      spd_lim_origin: [5.0, 5.0, 5.0]\n"
              "      spd_lim_max: [10.0, 10.0]\n";
  }
  const gme::Document broken = gme::readYaml(brokenPath);
  check(broken.routes.size() == 1 && broken.routes.front().centerline.size() == 2,
        "mismatched guidance block still loads the points");
  if (broken.routes.size() == 1 && broken.routes.front().guidance.size() == 2) {
    check(!broken.routes.front().guidance[0].hasSourceLimit,
          "mismatched guidance block drops the origin limits");
    check(!broken.routes.front().guidance[0].hasMaxOverride,
          "mismatched guidance block drops the point caps");
  }

  std::error_code error;
  std::filesystem::remove_all(directory, error);
}

}  // namespace

int main() {
  testEnuRoundTrip();
  testFirstPointIsOrigin();
  testAzimuth();
  testGeometryAlgorithms();
  testStitchPolylines();
  testPointAttributes();
  testHistory();
  testOriginStableAfterDeletingFirstPoint();
  testFormatRoundTrips();
  testMultiRouteAttributesRoundTrip();
  testAlignmentTransform();
  testGuidanceStraight();
  testGuidanceCurvatureArc();
  testGuidanceReverseAndControlFrame();
  testGuidanceCsvColumns();
  testGuidanceOptions();
  testGuidanceSpeedLimits();
  testUploadedSample();
  testYamlRoundTrip();
  testYamlProjectMetadata();
  testHdmapRoundTrip();
  testLoadRtkSampleYaml();

  if (failures == 0) {
    std::cout << "all tests passed\n";
    return 0;
  }
  std::cerr << failures << " test(s) failed\n";
  return 1;
}
