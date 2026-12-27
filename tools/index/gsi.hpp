#pragma once

// sims_index --gsi: the game's pictures as the PS2 draws them (Base/GsImage.hpp), for ps2/make_iso.py. Requests are
// read from standard input until it ends, each answered on standard output: a 4-byte length, little endian, a byte
// that says how the game uses the picture (see Convert in gsi.cpp; ps2/make_iso.py chooses), and the file. The answer is a 4-byte length and the
// picture; 0 for one that is to stay as it is.
int ConvertPictures();
