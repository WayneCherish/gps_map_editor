#pragma once

#include "core/document.hpp"

#include <filesystem>

namespace gme {

Document readCsv(const std::filesystem::path& path);
void writeCsv(const Document& document, const std::filesystem::path& path);

}  // namespace gme
