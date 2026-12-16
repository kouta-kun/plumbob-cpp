#include "SimsSDL/SpirvReflection.hpp"

#include <SDL3/SDL_gpu.h>

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "Base/Exceptions.hpp"
#include "Base/File.hpp"

namespace SimsSDL {

std::optional<SpirvReflection::ShaderResources> SpirvReflection::TryReflectFile(const std::string& spvPath) {
    std::error_code ignored;
    if (!std::filesystem::is_regular_file(spvPath, ignored)) return std::nullopt;
    return Reflect(Base::ReadAllBytes(spvPath));
}

SpirvReflection::ShaderResources SpirvReflection::Reflect(const Base::Bytes& bytecode) {
    constexpr std::uint32_t magic = 0x07230203;
    enum : std::uint32_t {
        OpEntryPoint = 15, OpTypeSampledImage = 27, OpTypeArray = 28, OpTypeRuntimeArray = 29, OpTypePointer = 32,
        OpFunction = 54, OpFunctionEnd = 56, OpVariable = 59, OpDecorate = 71,
        ExecutionModelFragment = 4,
        StorageClassUniformConstant = 0, StorageClassUniform = 2, StorageClassStorageBuffer = 12,
        DecorationBlock = 2, DecorationBufferBlock = 3, DecorationBinding = 33,
    };
    if (bytecode.size() < 20 || (bytecode.size() & 3) != 0)
        throw Base::InvalidDataException("Invalid SPIR-V bytecode length.");
    std::vector<std::uint32_t> words(bytecode.size() / 4);
    std::memcpy(words.data(), bytecode.data(), bytecode.size());
    if (words[0] != magic) throw Base::InvalidDataException("Unexpected SPIR-V magic.");

    int stage = SDL_GPU_SHADERSTAGE_VERTEX;
    std::unordered_set<std::uint32_t> blocks, bufferBlocks, sampledImages, referencedIds;
    std::unordered_map<std::uint32_t, std::uint32_t> bindings, arrayElements, pointerPointees;
    struct Variable {
        std::uint32_t ResultTypeId, ResultId, StorageClass;
    };
    std::vector<Variable> variables;
    bool insideFunction = false;

    std::size_t pos = 5;
    while (pos < words.size()) {
        const auto header = words[pos];
        const std::size_t wordCount = header >> 16;
        const auto opcode = header & 0xFFFF;
        if (wordCount == 0 || pos + wordCount > words.size())
            throw Base::InvalidDataException("Malformed SPIR-V instruction.");
        if (opcode == OpFunction)
            insideFunction = true;
        else if (opcode == OpFunctionEnd)
            insideFunction = false;
        else if (insideFunction)
            for (std::size_t i = 1; i < wordCount; i++) referencedIds.insert(words[pos + i]);

        if (opcode == OpEntryPoint && wordCount >= 3) {
            stage = words[pos + 1] == ExecutionModelFragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX;
        } else if (opcode == OpDecorate && wordCount >= 3) {
            const auto target = words[pos + 1];
            const auto decoration = words[pos + 2];
            if (decoration == DecorationBlock) blocks.insert(target);
            else if (decoration == DecorationBufferBlock) bufferBlocks.insert(target);
            else if (decoration == DecorationBinding && wordCount >= 4) bindings[target] = words[pos + 3];
        } else if (opcode == OpTypeSampledImage && wordCount >= 2) {
            sampledImages.insert(words[pos + 1]);
        } else if ((opcode == OpTypeArray || opcode == OpTypeRuntimeArray) && wordCount >= 3) {
            arrayElements[words[pos + 1]] = words[pos + 2];
        } else if (opcode == OpTypePointer && wordCount >= 4) {
            pointerPointees[words[pos + 1]] = words[pos + 3];
        } else if (opcode == OpVariable && !insideFunction && wordCount >= 4) {
            variables.push_back({words[pos + 1], words[pos + 2], words[pos + 3]});
        }
        pos += wordCount;
    }

    ShaderResources resources{stage, 0, 0, 0};
    for (const auto& variable : variables) {
        const auto binding = bindings.find(variable.ResultId);
        if (binding == bindings.end() || !referencedIds.contains(variable.ResultId)) continue;
        const auto pointer = pointerPointees.find(variable.ResultTypeId);
        if (pointer == pointerPointees.end()) continue;
        auto pointee = pointer->second;
        for (auto element = arrayElements.find(pointee); element != arrayElements.end();
             element = arrayElements.find(pointee))
            pointee = element->second;

        const auto slots = binding->second + 1;
        if (variable.StorageClass == StorageClassUniformConstant && sampledImages.contains(pointee))
            resources.Samplers = std::max(resources.Samplers, slots);
        else if (variable.StorageClass == StorageClassStorageBuffer ||
                 (variable.StorageClass == StorageClassUniform && bufferBlocks.contains(pointee)))
            resources.StorageBuffers = std::max(resources.StorageBuffers, slots);
        else if (variable.StorageClass == StorageClassUniform && blocks.contains(pointee))
            resources.UniformBuffers = std::max(resources.UniformBuffers, slots);
    }
    return resources;
}

}  // namespace SimsSDL
