#pragma once

#include <string>
#include <vector>

namespace SimsSimulation {

// The serving modes of the command line. The authoring and audit tools are not ported yet.
struct ServingEntry {
    static int Run(const std::vector<std::string>& args);
};

}  // namespace SimsSimulation
