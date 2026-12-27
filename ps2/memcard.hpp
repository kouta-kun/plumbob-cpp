#pragma once

#include <functional>
#include <string>

// The save on a memory card: one directory, BASIMS-00001PLUMBOB, with the icon the console's browser shows and one file holding
// everything the game has changed (ps2/savestore.hpp). A new save is written whole beside the old one and read back
// before the old one goes, so that pulling the card, or the plug, leaves one of the two.
namespace ps2::card {

// Loads the card's modules (after the controller's, whose serial driver they share) and looks for a card.
void Open();
// Puts the card's save into the file table; before the game reads any of its data. Returns what to tell the player,
// or nothing.
std::string Load();
// Writes the save if anything has changed since the last one, calling `writing` before the writing, which takes a
// second or two. Returns what to tell the player, or nothing; a failure is told once, and tried again every so often.
std::string Flush(const std::function<void()>& writing);
// Whether there is anything for Flush to do.
bool Pending();

}  // namespace ps2::card
