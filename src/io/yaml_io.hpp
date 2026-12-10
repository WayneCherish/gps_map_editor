#pragma once

#include "core/document.hpp"

#include <filesystem>

namespace gme {

// Reads the rtk_demos waypoint YAML format (ENU-projected segments + POIs).
Document readYaml(const std::filesystem::path& path);

// Writes the document in the rtk_demos waypoint YAML format. This is the
// editor's primary save format.
void writeYaml(const Document& document, const std::filesystem::path& path);

}  // namespace gme
