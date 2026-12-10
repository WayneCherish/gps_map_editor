#pragma once

#include <filesystem>
#include <string>

namespace gme::io_detail {

std::string readTextFile(const std::filesystem::path& path);
void writeTextAtomic(const std::filesystem::path& path, const std::string& contents);
std::string trim(std::string value);
std::string lowercase(std::string value);

}  // namespace gme::io_detail
