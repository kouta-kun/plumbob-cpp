#pragma once

// InstalledGameLanguage.cs: the language of Sims.exe's version resource.
#include <cstdint>
#include <optional>
#include <string>

#include "Base/Memory.hpp"

namespace SimsSDL {

struct InstalledGameLanguage {
    int Code = 1;
    std::string Name = "English (US)";
    std::optional<std::uint16_t> WindowsLanguageID;

    static InstalledGameLanguage EnglishUS() { return {}; }
    // English (US) when there is no readable Sims.exe or it names no known language.
    static InstalledGameLanguage Detect(const std::string& gameRoot);
    static std::optional<InstalledGameLanguage> Parse(Base::ByteSpan data);

    friend bool operator==(const InstalledGameLanguage&, const InstalledGameLanguage&) = default;
};

}  // namespace SimsSDL
