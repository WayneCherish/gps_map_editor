#include "io/document_io.hpp"

#include "io/csv_io.hpp"
#include "io/geojson_io.hpp"
#include "io/io_internal.hpp"
#include "io/osm_io.hpp"
#include "io/yaml_io.hpp"

#include <stdexcept>
#include <string>

namespace gme {
namespace {

std::string extension(const std::filesystem::path& path) {
  return io_detail::lowercase(path.extension().string());
}

}  // namespace

Document openDocument(const std::filesystem::path& path, std::int64_t osmLaneId) {
  const std::string ext = extension(path);
  try {
    if (ext == ".csv") return readCsv(path);
    if (ext == ".geojson" || ext == ".json") return readGeoJson(path);
    if (ext == ".osm") return readOsm(path, osmLaneId);
    // .hdmap is the HiL format (format_version: hil_map_v1); it is YAML
    // content with extra metadata fields, so the same reader handles it.
    if (ext == ".yaml" || ext == ".yml" || ext == ".hdmap") return readYaml(path);
  } catch (const std::exception& error) {
    throw std::runtime_error("cannot open document " + path.string() + ": " + error.what());
  }
  throw std::runtime_error("unsupported document extension: " + ext);
}

void saveDocument(const Document& document, const std::filesystem::path& path) {
  const std::string ext = extension(path);
  try {
    if (ext == ".csv") {
      writeCsv(document, path);
      return;
    }
    if (ext == ".geojson" || ext == ".json") {
      writeGeoJson(document, path);
      return;
    }
    if (ext == ".osm") {
      writeOsm(document, path);
      return;
    }
    if (ext == ".yaml" || ext == ".yml" || ext == ".hdmap") {
      writeYaml(document, path);
      return;
    }
  } catch (const std::exception& error) {
    throw std::runtime_error("cannot save document " + path.string() + ": " + error.what());
  }
  throw std::runtime_error("unsupported document extension: " + ext);
}

}  // namespace gme
