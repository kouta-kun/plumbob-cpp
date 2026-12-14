#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "SimsEngine/Formats/IffFile.hpp"
#include "SimsEngine/Formats/ObjectDefinition.hpp"

namespace SimsEngine::Formats {

struct BhavInstruction {
    static constexpr std::uint8_t Error = 0xFD, ReturnTrue = 0xFE, ReturnFalse = 0xFF;

    std::uint16_t Opcode = 0;
    std::uint8_t TrueTarget = 0;
    std::uint8_t FalseTarget = 0;
    std::array<std::uint8_t, 8> Operand{};
    bool Breakpoint = false;
};

class Bhav {
public:
    static Bhav Read(const IffFile& file, const IffChunk& chunk);

    Bhav(std::uint16_t signature, std::uint8_t type, std::uint8_t arguments, std::uint8_t locals, std::uint32_t version,
         std::vector<BhavInstruction> instructions, int trailing);

    std::uint16_t Signature() const { return signature_; }
    std::uint8_t Type() const { return type_; }
    std::uint8_t StoredArgumentCount() const { return storedArgumentCount_; }
    std::uint8_t StoredLocalCount() const { return storedLocalCount_; }
    std::uint32_t TreeVersion() const { return treeVersion_; }
    const std::vector<BhavInstruction>& Instructions() const { return instructions_; }
    int TrailingBytes() const { return trailingBytes_; }
    std::uint8_t ArgumentCount() const;
    std::uint8_t LocalCount() const;
    bool StartsAtCallerInstruction() const { return type_ == 4; }

    // The arguments a Gosub instruction passes, built once per instruction. Null: none.
    template <typename Build>
    const std::vector<std::int16_t>* GosubParameters(int index, const Build& build) const {
        const std::lock_guard lock(*gosubLock_);
        if (gosubParameters_.empty()) gosubParameters_.resize(instructions_.size());
        auto& cached = gosubParameters_.at(index);
        if (!cached) cached = build(*this, index);
        return *cached ? &**cached : nullptr;
    }

private:
    std::uint16_t signature_;
    std::uint8_t type_;
    std::uint8_t storedArgumentCount_;
    std::uint8_t storedLocalCount_;
    std::uint32_t treeVersion_;
    std::vector<BhavInstruction> instructions_;
    int trailingBytes_;
    std::shared_ptr<std::mutex> gosubLock_ = std::make_shared<std::mutex>();
    mutable std::vector<std::optional<std::optional<std::vector<std::int16_t>>>> gosubParameters_;
};

struct Bcon {
    bool TuningOverride = false;
    std::vector<std::int16_t> Constants;

    static Bcon Read(const IffFile& file, const IffChunk& chunk);
};

}  // namespace SimsEngine::Formats
