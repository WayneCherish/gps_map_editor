#pragma once

#include "core/document.hpp"

#include <cstdint>
#include <filesystem>

namespace gme {

Document openDocument(const std::filesystem::path& path, std::int64_t osmLaneId = 0);
void saveDocument(const Document& document, const std::filesystem::path& path);

}  // namespace gme
