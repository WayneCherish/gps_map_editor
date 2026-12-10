#include "core/geo.hpp"
#include "core/geometry.hpp"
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
#include <iostream>
#include <stdexcept>
#include <string>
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
  testUploadedSample();
  testYamlRoundTrip();
  testLoadRtkSampleYaml();

  if (failures == 0) {
    std::cout << "all tests passed\n";
    return 0;
  }
  std::cerr << failures << " test(s) failed\n";
  return 1;
}
