#pragma once

#include "core/document.hpp"

#include <filesystem>

namespace gme {

Document readGeoJson(const std::filesystem::path& path);
void writeGeoJson(const Document& document, const std::filesystem::path& path);

}  // namespace gme
