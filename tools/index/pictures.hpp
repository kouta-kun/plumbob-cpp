#pragma once

#include <string>

#include "SimsEngine/Content/ObjectRegistry.hpp"

// <game>'s catalog pictures, made by the catalog pages' own code, as SimsSimulation/CatalogPictures.hpp reads them.
// `session` is a folder for the pictures on the way; it is removed.
void WriteCatalogPictures(const SimsEngine::Content::ObjectRegistry& registry, const std::string& game,
                          const std::string& session, const std::string& path);
