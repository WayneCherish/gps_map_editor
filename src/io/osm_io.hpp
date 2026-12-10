#pragma once

#include "core/document.hpp"

#include <cstdint>
#include <filesystem>

namespace gme {

// laneId == 0 selects the first lanelet relation in document order.
Document readOsm(const std::filesystem::path& path, std::int64_t laneId = 0);
void writeOsm(const Document& document, const std::filesystem::path& path);

}  // namespace gme
