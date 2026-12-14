#pragma once

#include <charconv>
#include <cstdint>
#include <initializer_list>
#include <string>

#include "Base/BinaryPrimitives.hpp"
#include "Base/Memory.hpp"
#include "Base/Text.hpp"

namespace SimsEngine::Tests {

class CharacterWriter {
public:
    explicit CharacterWriter(bool text) : isText_(text) {}

    CharacterWriter& CmxHeader() {
        if (isText_) text_ += "// Character File. Copyright 1997, Maxis Inc.\r\nversion 300\r\n";
        return *this;
    }
    CharacterWriter& Int(int value) { return Ints({value}); }
    CharacterWriter& Ints(std::initializer_list<int> values) {
        if (isText_)
            Line(values, [](int value) { return std::to_string(value); });
        else
            for (const int value : values) Little(static_cast<std::uint32_t>(value));
        return *this;
    }
    CharacterWriter& Float(float value) { return Floats({value}); }
    CharacterWriter& Floats(std::initializer_list<float> values) {
        if (isText_)
            Line(values, [](float value) {
                char text[32];
                return std::string(text, std::to_chars(text, text + sizeof text, value).ptr);
            });
        else
            for (const float value : values)
                Little(static_cast<std::uint32_t>(Base::BinaryPrimitives::SingleToInt32Bits(value)));
        return *this;
    }
    CharacterWriter& Str(const std::string& value) {
        if (isText_) {
            text_ += value + "\r\n";
            return *this;
        }
        const auto bytes = Base::Encoding::Latin1().GetBytes(value);
        if (bytes.size() < 0xFF) {
            bytes_.push_back(static_cast<std::uint8_t>(bytes.size()));
        } else {
            bytes_.push_back(0xFF);
            Little(static_cast<std::uint32_t>(bytes.size()));
        }
        bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
        return *this;
    }
    CharacterWriter& Raw(const Base::Bytes& bytes) {
        if (isText_)
            text_ += Base::Encoding::Latin1().GetString(bytes);
        else
            bytes_.insert(bytes_.end(), bytes.begin(), bytes.end());
        return *this;
    }
    Base::Bytes ToArray() const { return isText_ ? Base::Encoding::Latin1().GetBytes(text_) : bytes_; }
    static Base::Bytes U32(std::uint32_t value) {
        Base::Bytes bytes(4);
        Base::BinaryPrimitives::WriteUInt32LittleEndian(bytes, value);
        return bytes;
    }

private:
    template <typename T, typename Show>
    void Line(std::initializer_list<T> values, const Show& show) {
        bool first = true;
        for (const T value : values) {
            if (!first) text_ += ' ';
            first = false;
            text_ += show(value);
        }
        text_ += "\r\n";
    }
    void Little(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) bytes_.push_back(static_cast<std::uint8_t>(value >> shift));
    }

    bool isText_;
    Base::Bytes bytes_;
    std::string text_;
};

}  // namespace SimsEngine::Tests
