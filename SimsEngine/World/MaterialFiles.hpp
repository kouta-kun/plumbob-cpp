#pragma once

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "SimsEngine/World/FloorCatalog.hpp"

// The parts of System.IO and char the material catalogs use. No C# counterpart.
namespace SimsEngine::World::MaterialFiles {

// Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories): a directory's files before its
// subdirectories', breadth first. With options: skip hidden entries and inaccessible directories.
std::vector<std::string> EnumerateAllFiles(const std::string& root, bool enumerationOptions);
// Every *{extension} file under root, ordered by relative path, ignoring case.
std::vector<std::string> FilesByRelativePath(const std::string& root, const std::string& extension);
std::string ToLowerInvariant(std::string_view text);
// The dynamic entry's own price: STR# 0, string 1. False where the C# `continue`s.
bool TryReadPrice(const DynamicMaterialEntry& entry, std::uint8_t language, int& price);

}  // namespace SimsEngine::World::MaterialFiles
