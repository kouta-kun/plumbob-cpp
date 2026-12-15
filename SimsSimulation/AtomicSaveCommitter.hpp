#pragma once

#include <optional>
#include <string>
#include <vector>

#include "Base/Memory.hpp"

namespace SimsSimulation {

struct AtomicSaveCommitter {
    // The bytes must stay alive until Commit returns.
    struct StagedWrite {
        std::string TargetPath;
        Base::ByteSpan Bytes;
    };

    // Writes every file, or restores the previous contents of all of them if anything fails.
    static void Commit(const std::string& profileRoot, const std::vector<StagedWrite>& writes,
                       const std::vector<std::string>& deletes = {});
    // Rolls back a commit that was interrupted; returns whether one was found.
    static bool RecoverIfNeeded(const std::string& profileRoot, bool sweepStaleTemps = true);
};

}  // namespace SimsSimulation
