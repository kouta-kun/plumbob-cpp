#include "ps2/vu1.hpp"

#include <kernel.h>

#include <algorithm>
#include <bit>
#include <cstring>

extern "C" std::uint32_t vu1_avatar_code[], vu1_avatar_code_end[];

namespace ps2::vu1 {
namespace {

// The VIF1 DMA channel and the VIF's status.
volatile std::uint32_t* const Chcr = reinterpret_cast<volatile std::uint32_t*>(0x10009000);
volatile std::uint32_t* const Qwc = reinterpret_cast<volatile std::uint32_t*>(0x10009020);
volatile std::uint32_t* const Tadr = reinterpret_cast<volatile std::uint32_t*>(0x10009030);
volatile std::uint32_t* const VifStat = reinterpret_cast<volatile std::uint32_t*>(0x10003C00);

// VIF codes.
constexpr std::uint32_t Nop = 0, Stcycl = 0x01000101, Mscal = 0x14000000, Flush = 0x11000000, Flusha = 0x13000000;
constexpr std::uint32_t Unpack(int count, int address) { return 0x6C000000u | ((count & 0xFF) << 16) | address; }

// DMA tags: what follows, what is elsewhere, and the last.
enum Tag : std::uint32_t { Cnt = 1, Ref = 3, End = 7 };

constexpr int Batch = 84;          // vertices: three quadwords each, and an unpack takes 255 at most
constexpr int HeaderWords = 9 * 4;

struct alignas(16) Chain {
    std::uint32_t Words[1024];
    int Used = 0;
    void Add(Tag id, int quadwords, const void* address, std::uint32_t first, std::uint32_t second) {
        Words[Used++] = static_cast<std::uint32_t>(quadwords) | (static_cast<std::uint32_t>(id) << 28);
        Words[Used++] = reinterpret_cast<std::uint32_t>(address) & 0x1FFFFFFF;
        Words[Used++] = first;
        Words[Used++] = second;
    }
};
Chain g_chain;

void Kick() {
    SyncDCache(g_chain.Words, g_chain.Words + g_chain.Used);
    *Qwc = 0;
    *Tadr = reinterpret_cast<std::uint32_t>(g_chain.Words) & 0x1FFFFFFF;
    asm volatile("sync.l");
    *Chcr = 0x145;  // from memory, a chain, the tags' upper halves sent too, start
    asm volatile("sync.l");
    while (*Chcr & 0x100) {
    }
    while (*VifStat & 0xF) {  // unpacking, or waiting for VU1 or the GIF
    }
    g_chain.Used = 0;
}

}  // namespace

void Init() {
    const auto words = static_cast<int>(vu1_avatar_code_end - vu1_avatar_code);
    const int instructions = words / 2;  // 64 bits each
    SyncDCache(vu1_avatar_code, vu1_avatar_code_end);
    // MPG loads at most 256 instructions; the program is far shorter.
    g_chain.Add(Ref, (words + 3) / 4, vu1_avatar_code, Nop, 0x4A000000u | ((instructions & 0xFF) << 16));
    g_chain.Add(End, 0, nullptr, Flush, Nop);
    Kick();
}

void Submit(const Draw& draw) {
    const auto* vertices = static_cast<const std::uint8_t*>(draw.Vertices);
    SyncDCache(const_cast<std::uint8_t*>(vertices), const_cast<std::uint8_t*>(vertices) + draw.Count * 48);
    for (int at = 0; at < draw.Count; at += Batch) {
        const int count = std::min(Batch, draw.Count - at);
        // Room for this batch's tags and header, and the end.
        if (g_chain.Used + HeaderWords + 20 > static_cast<int>(std::size(g_chain.Words))) {
            g_chain.Add(End, 0, nullptr, Flusha, Nop);
            Kick();
        }
        g_chain.Add(Cnt, HeaderWords / 4, nullptr, Stcycl, Unpack(HeaderWords / 4, 0));
        std::uint32_t* header = &g_chain.Words[g_chain.Used];
        std::memset(header, 0, HeaderWords * 4);
        const auto put = [header](int quadword, float x, float y, float z, float w) {
            const float values[4] = {x, y, z, w};
            std::memcpy(header + quadword * 4, values, 16);
        };
        put(1, draw.Scale[0], draw.Scale[1], draw.Scale[2], 0);
        put(2, draw.Offset[0], draw.Offset[1], draw.Offset[2], 65535.0f);
        put(3, draw.TextureScale[0], draw.TextureScale[1], 0, 0);
        std::memcpy(header + 4 * 4, draw.Colour, 16);
        header[5 * 4] = static_cast<std::uint32_t>(count);
        // PACKED, three registers (ST 2, RGBAQ 1, XYZ2 5), the last of the packet.
        header[6 * 4] = static_cast<std::uint32_t>(count) | 0x8000u;
        header[6 * 4 + 1] = 3u << 28;
        header[6 * 4 + 2] = 0x2u | (0x1u << 4) | (0x5u << 8);
        put(7, draw.Centre[0], draw.Centre[1], 0, 0);
        put(8, 1.0f / draw.HalfExtent[0], 1.0f / draw.HalfExtent[1], 0, 0);
        g_chain.Used += HeaderWords;
        g_chain.Add(Ref, count * 3, vertices + at * 48, Nop, Unpack(count * 3, 9));
        // FLUSHA first: what the other path still holds has to reach the GS before this program's packet does.
        g_chain.Add(Cnt, 0, nullptr, Flusha, Mscal);
        g_chain.Add(Cnt, 0, nullptr, Flush, Nop);
    }
    g_chain.Add(End, 0, nullptr, Flusha, Nop);
    Kick();
}

}  // namespace ps2::vu1
