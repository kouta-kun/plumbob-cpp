// Sim meshes drawn by VU1 (PATH1), straight from the vertex buffer the client filled.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ps2::vu1 {

struct Draw {
    const void* Vertices = nullptr;  // 48 bytes each, on a quadword: position, texture coordinates, normal
    int Count = 0;                   // a multiple of three
    float Scale[3] = {}, Offset[3] = {};  // position to GS screen units and depth
    float TextureScale[2] = {1, 1};
    std::uint32_t Colour[4] = {};
    float Centre[2] = {}, HalfExtent[2] = {1, 1};  // GS units: a triangle with a corner outside this is left out
};

// Uploads the program. Call once, after the DMA controller is set up.
void Init();

// Sends and waits. Everything queued for the GS by the other path has to have been sent already.
void Submit(const Draw& draw);

}  // namespace ps2::vu1
