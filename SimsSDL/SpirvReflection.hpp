#pragma once

// SpirvReflection.cs: how many samplers and buffers a compiled shader uses.
#include <cstdint>
#include <optional>
#include <string>

#include "Base/Memory.hpp"

namespace SimsSDL {

struct SpirvReflection {
    struct ShaderResources {
        int Stage = 0;
        std::uint32_t Samplers = 0, StorageBuffers = 0, UniformBuffers = 0;
    };
    // Null when the file is not there.
    static std::optional<ShaderResources> TryReflectFile(const std::string& spvPath);
    static ShaderResources Reflect(const Base::Bytes& bytecode);
};

}  // namespace SimsSDL
