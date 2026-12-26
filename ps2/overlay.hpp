// The code of the neighbourhood screens and of buy and build mode, which playing a house does not run. Its memory holds
// the disc cache while it is away; a call into it reads it back from the disc first (the stubs of ps2/overlay_gen.py).
#pragma once

namespace ps2::overlay {

// The file the code is read back from. Without it, or if it does not fit, the code stays for good.
void Init(const char* path);
// Gives the code's memory to the disc cache. Only where none of that code is running or about to be returned into.
void Release();

}  // namespace ps2::overlay
