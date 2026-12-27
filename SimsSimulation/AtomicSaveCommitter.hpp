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

    // Where the file system can take back a group of writes itself (the PS2's, in memory: ps2/savestore.hpp): the
    // files are then written where they are, without the temporaries and the journal of copies.
    struct Transaction {
        void (*Begin)();
        void (*Commit)();
        void (*Rollback)();
    };
    static const Transaction* InPlace;

    // Writes every file, or restores the previous contents of all of them if anything fails.
    static void Commit(const std::string& profileRoot, const std::vector<StagedWrite>& writes,
                       const std::vector<std::string>& deletes = {});
    // Rolls back a commit that was interrupted; returns whether one was found.
    static bool RecoverIfNeeded(const std::string& profileRoot, bool sweepStaleTemps = true);
};

}  // namespace SimsSimulation
