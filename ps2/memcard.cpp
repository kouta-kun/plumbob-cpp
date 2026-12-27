#include "ps2/memcard.hpp"

#include <SDL3/SDL.h>
#include <libmc.h>
#include <loadfile.h>
#include <sifrpc.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "ps2/savestore.hpp"
#include "ps2/vfs.hpp"


namespace ps2::card {

namespace {

using Base::SaveDelta::Bytes;

// Named as the console's games name theirs: the area (BA), the disc's serial (SIMS_000.01 in ps2/make_iso.py) and a
// name. PCSX2's folder cards show a game only the directories with its serial.
#define SAVE_DIRECTORY "/BASIMS-00001PLUMBOB"
constexpr const char* Directory = SAVE_DIRECTORY;
// The save is in one of these: a new one is written under the other name, and the old one deleted once the new one is
// read back. (The console's own card server has no rename.) The higher write number wins.
constexpr const char* SaveFiles[2] = {SAVE_DIRECTORY "/save.a", SAVE_DIRECTORY "/save.b"};
constexpr const char* KeptFile = SAVE_DIRECTORY "/save.bak";
constexpr const char* IconSys = SAVE_DIRECTORY "/icon.sys";
constexpr const char* IconFile = SAVE_DIRECTORY "/plumbob.icn";
constexpr Uint64 RetryAfter = 30'000;
constexpr std::size_t LargestSave = 4 << 20;

bool Ready = false;
int Port = -1;              // the card last used
std::uint32_t Lineage = 0;  // of the save loaded or written; 0 before either
std::uint32_t Sequence = 0;
std::uint32_t WrittenCrc = 0;  // of the entries on the card, to write nothing twice
Uint64 FailedAt = 0;
bool Told = false;

unsigned char Buffer[4096] __attribute__((aligned(64)));

int Done() {
    int result = -1;
    mcSync(0, nullptr, &result);
    return result;
}

// The result of an operation started with `started`.
int Wait(int started) { return started == 0 ? Done() : -100; }

enum class Card { None, Unformatted, Usable };

Card Look(int port, int& freeClusters) {
    int type = 0, format = 0;
    freeClusters = 0;
    const int result = Wait(mcGetInfo(port, 0, &type, &freeClusters, &format));
    if (result < -2 || type != sceMcTypePS2) return Card::None;
    return result == -2 || format == 0 ? Card::Unformatted : Card::Usable;
}

bool Exists(int port, const char* name) {
    const int file = Wait(mcOpen(port, 0, name, sceMcFileAttrReadable));
    if (file < 0) return false;
    Wait(mcClose(file));
    return true;
}

// Up to `limit` bytes of a file; false when there is none.
bool ReadFile(int port, const char* name, Bytes& out, std::size_t limit = LargestSave) {
    const int file = Wait(mcOpen(port, 0, name, sceMcFileAttrReadable));
    if (file < 0) return false;
    out.clear();
    bool read = true;
    while (out.size() < limit) {
        const int got = Wait(mcRead(file, Buffer, static_cast<int>(std::min(sizeof Buffer, limit - out.size()))));
        if (got < 0) read = false;
        if (got <= 0) break;
        out.insert(out.end(), Buffer, Buffer + got);
    }
    Wait(mcClose(file));
    return read;
}

// Writes what is handed to it through the buffer, and keeps a CRC of it.
class Writer {
public:
    Writer(int port, const char* name)
        : file_(Wait(mcOpen(port, 0, name, sceMcFileAttrWriteable | sceMcFileCreateFile))) {}
    ~Writer() { Close(); }
    bool Put(const void* data, std::size_t size) {
        const auto* from = static_cast<const unsigned char*>(data);
        Crc_ = Base::SaveDelta::Crc({from, size}, Crc_);
        while (size > 0 && ok_) {
            const std::size_t part = std::min(size, sizeof Buffer - used_);
            std::memcpy(Buffer + used_, from, part);
            used_ += part;
            from += part;
            size -= part;
            if (used_ == sizeof Buffer) Drain();
        }
        return ok_;
    }
    // Whether everything is on the card.
    bool Close() {
        if (file_ < 0) return ok_;
        Drain();
        if (Wait(mcClose(file_)) != 0) ok_ = false;
        file_ = -1;
        return ok_;
    }
    bool Opened() const { return file_ >= 0; }
    std::uint32_t Crc() const { return Crc_; }

private:
    void Drain() {
        if (file_ < 0) ok_ = false;
        if (ok_ && used_ > 0 && Wait(mcWrite(file_, Buffer, static_cast<int>(used_))) != static_cast<int>(used_)) ok_ = false;
        used_ = 0;
    }
    int file_;
    bool ok_ = true;
    std::size_t used_ = 0;
    std::uint32_t Crc_ = 0;
};

// Reads a file back and says whether it is the `size` bytes with this CRC.
bool Verify(int port, const char* name, std::size_t size, std::uint32_t crc) {
    const int file = Wait(mcOpen(port, 0, name, sceMcFileAttrReadable));
    if (file < 0) return false;
    std::size_t done = 0;
    std::uint32_t found = 0;
    for (;;) {
        const int got = Wait(mcRead(file, Buffer, sizeof Buffer));
        if (got <= 0) break;
        found = Base::SaveDelta::Crc({Buffer, static_cast<std::size_t>(got)}, found);
        done += static_cast<std::size_t>(got);
    }
    Wait(mcClose(file));
    return done == size && found == crc;
}

// --- the icon ----------------------------------------------------------------------------------------------------

void Put16(Bytes& out, int value) {
    out.push_back(static_cast<std::uint8_t>(value));
    out.push_back(static_cast<std::uint8_t>(value >> 8));
}
void Put32(Bytes& out, std::uint32_t value) {
    Put16(out, static_cast<int>(value));
    Put16(out, static_cast<int>(value >> 16));
}
void PutFloat(Bytes& out, float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, 4);
    Put32(out, bits);
}

// A green plumbob (an eight-sided diamond), still, with a plain white texture that its vertices colour.
Bytes Icon() {
    Bytes out;
    Put32(out, 0x010000);
    Put32(out, 1);     // one shape
    Put32(out, 0x0F);  // a texture, compressed
    PutFloat(out, 1.0f);
    Put32(out, 24);  // vertices
    constexpr int Unit = 4096, Radius = Unit * 3 / 2, Top = -Unit * 5, Middle = -Unit * 11 / 4, Bottom = -Unit / 2;
    constexpr int Ring[4][2] = {{Radius, 0}, {0, Radius}, {-Radius, 0}, {0, -Radius}};
    for (int half = 0; half < 2; half++)
        for (int side = 0; side < 4; side++) {
            const int* a = Ring[side];
            const int* b = Ring[(side + 1) % 4];
            const int tip = half ? Bottom : Top;
            const int points[3][3] = {{0, tip, 0}, {half ? b[0] : a[0], Middle, half ? b[1] : a[1]},
                                      {half ? a[0] : b[0], Middle, half ? a[1] : b[1]}};
            // Outwards from the face, a unit long about.
            const int nx = (a[0] + b[0]) * 2 / 5, nz = (a[1] + b[1]) * 2 / 5, ny = half ? Unit * 2 / 3 : -Unit * 2 / 3;
            const int shade = 150 + 35 * ((side + half) % 3);
            for (const auto& point : points) {
                for (const int v : {point[0], point[1], point[2], Unit}) Put16(out, v);
                for (const int v : {nx, ny, nz, Unit}) Put16(out, v);
                Put16(out, 0);
                Put16(out, 0);
                for (const int v : {shade / 6, shade, shade / 4, 0x80}) out.push_back(static_cast<std::uint8_t>(v));
            }
        }
    Put32(out, 1);  // the animation: one frame of the one shape
    Put32(out, 1);
    PutFloat(out, 1.0f);
    Put32(out, 0);
    Put32(out, 1);
    for (const std::uint32_t v : {0u, 1u, 0u, 0u}) Put32(out, v);
    Put32(out, 4);  // the texture: one run of 128 x 128 white pixels
    Put16(out, 128 * 128);
    Put16(out, 0xFFFF);
    return out;
}

Bytes Description() {
    mcIcon icon{};
    std::memcpy(icon.head, "PS2D", 4);
    icon.trans = 0x60;
    constexpr int Colours[4][4] = {{16, 40, 90, 0}, {16, 40, 90, 0}, {4, 8, 24, 0}, {4, 8, 24, 0}};
    std::memcpy(icon.bgCol, Colours, sizeof Colours);
    constexpr float Directions[3][4] = {{0.5f, 0.5f, 0.5f, 0}, {0, -0.4f, -1, 0}, {-0.5f, -0.5f, 0.5f, 0}};
    constexpr float Lights[3][4] = {{0.6f, 0.6f, 0.6f, 0}, {0.3f, 0.3f, 0.3f, 0}, {0.2f, 0.2f, 0.2f, 0}};
    constexpr float Ambient[4] = {0.5f, 0.5f, 0.5f, 0};
    std::memcpy(icon.lightDir, Directions, sizeof Directions);
    std::memcpy(icon.lightCol, Lights, sizeof Lights);
    std::memcpy(icon.lightAmbient, Ambient, sizeof Ambient);
    // The title is Shift-JIS, letters in their wide forms; the second line starts at nlOffset.
    constexpr const char* Title = "PlumbobSaved game";
    icon.nlOffset = 7 * 2;
    auto* title = reinterpret_cast<unsigned char*>(icon.title);
    for (std::size_t i = 0; Title[i]; i++) {
        const char c = Title[i];
        const unsigned code = c >= 'A' && c <= 'Z' ? 0x8260 + (c - 'A') : c >= 'a' && c <= 'z' ? 0x8281 + (c - 'a') : 0x8140;
        title[i * 2] = static_cast<unsigned char>(code >> 8);
        title[i * 2 + 1] = static_cast<unsigned char>(code);
    }
    for (auto* name : {icon.view, icon.copy, icon.del}) std::strcpy(reinterpret_cast<char*>(name), "plumbob.icn");
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&icon);
    return Bytes(bytes, bytes + sizeof icon);
}

bool WriteBytes(int port, const char* name, const Bytes& bytes) {
    Writer file(port, name);
    file.Put(bytes.data(), bytes.size());
    return file.Close();
}

// --- loading -----------------------------------------------------------------------------------------------------

bool Parse(int port, const char* name, std::vector<Base::SaveDelta::Parsed>& entries, Base::SaveDelta::Header& header) {
    Bytes file;
    if (!ReadFile(port, name, file)) return false;
    try {
        entries = Base::SaveDelta::Read(file, header);
        return true;
    } catch (const std::exception& error) {
        std::printf("card: %s in slot %d: %s\n", name, port + 1, error.what());
        return false;
    }
}

// Which of the two files holds the newest whole save, and what is in it; -1 when neither has one. A write cut off
// leaves half a file, which does not count.
int Newest(int port, std::vector<Base::SaveDelta::Parsed>& entries, Base::SaveDelta::Header& header) {
    int newest = -1;
    for (int i = 0; i < 2; i++) {
        std::vector<Base::SaveDelta::Parsed> found;
        Base::SaveDelta::Header its;
        if (!Parse(port, SaveFiles[i], found, its) || (newest >= 0 && its.Sequence <= header.Sequence)) continue;
        entries = std::move(found);
        header = its;
        newest = i;
    }
    return newest;
}

bool HasSave(int port) { return Exists(port, SaveFiles[0]) || Exists(port, SaveFiles[1]); }

std::uint32_t NewLineage() {
    std::uint32_t count;
    asm volatile("mfc0 %0, $9" : "=r"(count));
    return (count ^ static_cast<std::uint32_t>(SDL_GetTicks()) * 0x9E3779B1u) | 1;
}

// The CRC of what the save would hold: the one Write ends the file with. (A CRC over the whole file, its own CRC
// included, comes out the same whatever is in it.)
std::uint32_t CrcOf(const std::vector<Base::SaveDelta::Entry>& entries) {
    std::uint32_t crc = 0;
    Base::SaveDelta::Write({}, entries, [&](const void* data, std::size_t size) {
        if (size == 8) std::memcpy(&crc, data, sizeof crc);  // the last part: the CRC and the end mark
        return true;
    });
    return crc;
}

// What went wrong, or nothing once the save is on the card.
std::string WriteSave(const std::vector<Base::SaveDelta::Entry>& entries, const std::function<void()>& writing) {
    // The card used last, or the first that has a save of the game's, or the first.
    int freeClusters = 0, port = -1;
    bool unformatted = false;
    for (const int candidate : {Port, 0, 1}) {
        if (candidate < 0) continue;
        int clusters = 0;
        const Card card = Look(candidate, clusters);
        unformatted = unformatted || card == Card::Unformatted;
        if (card != Card::Usable) continue;
        const bool saved = HasSave(candidate);
        if (port < 0 || saved) port = candidate, freeClusters = clusters;
        if (candidate == Port || saved) break;
    }
    if (port < 0)
        return unformatted ? "The memory card is not formatted. The game has not been saved."
                           : "There is no memory card. The game has not been saved.";

    // A cluster is a kilobyte; the directory and its entries take a few beside the files.
    // The save that is there stays until the new one is whole; anything else under the other name goes.
    int old = -1;
    Base::SaveDelta::Header theirs;
    {
        std::vector<Base::SaveDelta::Parsed> parsed;
        old = Newest(port, parsed, theirs);
    }
    const int next = old == 0 ? 1 : 0;
    Wait(mcDelete(port, 0, SaveFiles[next]));
    Look(port, freeClusters);
    const std::size_t size = Base::SaveDelta::WrittenSize(entries);
    int needed = static_cast<int>((size + 1023) / 1024) + 1;
    if (!Exists(port, IconSys)) needed += 9;
    const auto full = [&] {
        return "The memory card is full: the save needs " + std::to_string(needed) +
               " KB free. The game has not been saved" + (old >= 0 ? "; the save already on the card is kept." : ".");
    };
    if (freeClusters < needed) return full();
    if (writing) writing();

    const auto failed = std::string("The memory card could not be written. The game has not been saved.");
    Wait(mcMkDir(port, 0, Directory));  // fails when it is there
    for (const auto& [name, bytes] : {std::pair<const char*, Bytes (*)()>{IconFile, Icon}, {IconSys, Description}}) {
        if (Exists(port, name)) continue;
        if (!WriteBytes(port, name, bytes())) {
            Wait(mcDelete(port, 0, name));
            return failed;
        }
    }

    // Another game's save (the card was changed, or it was made with another disc) is kept aside, not lost.
    bool keep = false;
    if (old >= 0 && theirs.Lineage != Lineage) {
        Bytes whole;
        Wait(mcDelete(port, 0, KeptFile));
        keep = !ReadFile(port, SaveFiles[old], whole) || !WriteBytes(port, KeptFile, whole);
    }
    if (Lineage == 0) Lineage = NewLineage();
    const std::uint32_t number = std::max(Sequence, old >= 0 ? theirs.Sequence : 0) + 1;

    {
        Writer file(port, SaveFiles[next]);
        const bool written = Base::SaveDelta::Write({Lineage, number}, entries,
                                                    [&](const void* data, std::size_t n) { return file.Put(data, n); }) &&
                             file.Close();
        const std::uint32_t crc = file.Crc();
        if (!written || !Verify(port, SaveFiles[next], size, crc)) {
            file.Close();
            Wait(mcDelete(port, 0, SaveFiles[next]));
            return failed;
        }
    }
    if (old >= 0 && !keep) Wait(mcDelete(port, 0, SaveFiles[old]));
    Port = port;
    Sequence = number;
    std::printf("card: %u files, %u bytes written to slot %d\n", static_cast<unsigned>(entries.size()),
                static_cast<unsigned>(size), port + 1);
    return {};
}

}  // namespace

void Open() {
    SifInitRpc(0);
    if (SifLoadModule("rom0:MCMAN", 0, nullptr) < 0 || SifLoadModule("rom0:MCSERV", 0, nullptr) < 0 ||
        mcInit(MC_TYPE_MC) < 0) {
        std::printf("card: the memory card modules did not load\n");
        return;
    }
    Ready = true;
}

std::string Load() {
    if (!Ready) return "Memory cards cannot be used. The game will not be saved.";
    bool anyCard = false, unreadable = false;
    for (int port = 0; port < 2; port++) {
        int clusters = 0;
        const Card card = Look(port, clusters);
        if (card == Card::None) continue;
        anyCard = true;
        if (card != Card::Usable) continue;
        std::vector<Base::SaveDelta::Parsed> entries;
        Base::SaveDelta::Header header;
        if (Newest(port, entries, header) < 0) {
            unreadable = unreadable || HasSave(port);
            continue;
        }
        const std::size_t count = entries.size();
        if (!store::Apply(std::move(entries)))
            return "The save on the memory card was made with a different game disc and was not loaded. "
                   "It will be kept if you save.";
        Port = port;
        Lineage = header.Lineage;
        Sequence = header.Sequence;
        WrittenCrc = CrcOf(store::Entries());
        std::printf("card: save loaded from slot %d, %u files, write %u\n", port + 1, static_cast<unsigned>(count),
                    static_cast<unsigned>(header.Sequence));
        return {};
    }
    if (unreadable) return "The save on the memory card is damaged and was not loaded. It will be kept if you save.";
    std::printf("card: %s\n", anyCard ? "no save yet" : "no card");
    return anyCard ? std::string() : "There is no memory card. The game will not be saved until one is inserted.";
}

bool Pending() {
    if (!Ready || (FailedAt != 0 && SDL_GetTicks() - FailedAt < RetryAfter)) return false;
    return store::Dirty();
}

std::string Flush(const std::function<void()>& writing) {
    if (!Pending()) return {};
    // Nothing changes what is being written meanwhile.
    const std::lock_guard guard(vfs::Lock());
    std::string problem;
    try {
        const auto entries = store::Entries();
        const std::uint32_t crc = CrcOf(entries);
        if (crc != WrittenCrc) problem = WriteSave(entries, writing);
        if (problem.empty()) WrittenCrc = crc;
    } catch (const std::bad_alloc&) {
        problem = "There was not enough memory to save the game.";
    }
    if (problem.empty()) {
        store::Saved();
        FailedAt = 0;
        Told = false;
        return {};
    }
    std::printf("card: %s\n", problem.c_str());
    FailedAt = SDL_GetTicks();
    if (Told) return {};
    Told = true;
    return problem;
}

}  // namespace ps2::card
