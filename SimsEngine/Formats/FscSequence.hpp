#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Base/Memory.hpp"

namespace SimsEngine::Formats {

struct FscNote {
    std::uint16_t Volume = 0;
    bool Rand = false;
    std::uint16_t LrPan = 0;
    std::uint16_t FbPan = 0;
    bool Rand2 = false;
    std::uint16_t Fin = 0;
    std::uint16_t Fout = 0;
    std::uint16_t Delay = 0;
    bool Rand3 = false;
    std::uint16_t Loop = 0;
    bool Loop2 = false;
    std::uint16_t Quant = 0;
    std::uint16_t Prob = 0;
    std::int16_t PitchL = 0;
    std::int16_t PitchR = 0;
    bool Fast = false;
    std::uint16_t GroupId = 0;
    bool Stereo = false;
    std::string Filename;
    friend bool operator==(const FscNote&, const FscNote&) = default;
};

class FscSequence {
public:
    const std::string& VersionCode() const { return versionCode_; }
    std::uint16_t MasterVolume() const { return header_[0]; }
    std::uint16_t Priority() const { return header_[1]; }
    std::uint16_t Min() const { return header_[2]; }
    std::uint16_t Max() const { return header_[3]; }
    std::uint16_t Rows() const { return header_[4]; }
    std::uint16_t Columns() const { return header_[5]; }
    std::uint16_t Tempo() const { return header_[6]; }
    std::uint16_t BeatsPerBar() const { return header_[7]; }
    std::uint16_t SelX() const { return header_[8]; }
    std::uint16_t SelY() const { return header_[9]; }
    std::uint16_t QuanX() const { return header_[10]; }
    std::uint16_t QuanY() const { return header_[11]; }
    std::uint16_t DiffX() const { return header_[12]; }
    std::uint16_t DiffY() const { return header_[13]; }
    const std::vector<FscNote>& Notes() const { return notes_; }
    const std::vector<int>& RandomJumpPoints() const { return randomJumpPoints_; }

    static FscSequence Read(Base::ByteSpan bytes, const std::string& source = "FSC");

private:
    FscSequence(std::string versionCode, std::vector<std::uint16_t> header, std::vector<FscNote> notes,
                std::vector<int> randomJumpPoints)
        : versionCode_(std::move(versionCode)), header_(std::move(header)), notes_(std::move(notes)),
          randomJumpPoints_(std::move(randomJumpPoints)) {}

    std::string versionCode_;
    std::vector<std::uint16_t> header_;
    std::vector<FscNote> notes_;
    std::vector<int> randomJumpPoints_;
};

}  // namespace SimsEngine::Formats
