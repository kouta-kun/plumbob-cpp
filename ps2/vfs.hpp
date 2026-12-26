// The disc's files under "pak:". ps2/make_iso.py packs them into a few large archives, since the game's names do not
// fit ISO 9660, and vfs.cpp answers the file calls for them.
#pragma once

namespace ps2 {
// Reads the index from the disc. Returns false when there is none.
bool MountDisc();
}
