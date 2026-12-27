#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Base/SaveDelta.hpp"

// What the game has changed of its own data (the profile under pak:/work), kept packed against the disc's files
// (Base/SaveDelta.hpp): in memory for the game to read, and as it is in the save on the memory card. So a changed
// house takes a few kilobytes, and writing the save needs no memory beyond what is held already.
// Paths are below "pak:", as ps2/vfs.cpp has them.
namespace ps2::store {

using Memory = std::vector<char>;

// Called by ps2/vfs.cpp, with its lock held.
bool Tracked(const std::string& path);
void BeforeChange(const std::string& path);  // before a file is written to or removed
void Written(const std::string& path);       // its last writer has closed it
void Removed(const std::string& path);       // before the node goes
std::shared_ptr<Memory> Unpack(const std::string& path);  // of a packed file; null if it cannot be made

// Groups of writes that stand or fall together (SimsSimulation/AtomicSaveCommitter.hpp).
void Begin();
void Commit();
void Rollback();

// For the card (ps2/memcard.cpp). Changes since Saved, outside a group and with nothing open for writing.
bool Dirty();
void Saved();
std::vector<Base::SaveDelta::Entry> Entries();
// Puts a save's files in place, all or none; false if one was made against a file this disc has another copy of.
bool Apply(std::vector<Base::SaveDelta::Parsed>&& entries);

}  // namespace ps2::store
