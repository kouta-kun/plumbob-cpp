#pragma once

// One copy of each distinct string, kept for the life of the program. Many records name the same folder, file or
// archive (every chunk of a disk IFF names its file); they hold the pointer instead of a string of their own.
// The pointers are never invalidated, and two pooled strings are equal exactly when their pointers are.
#include <string>
#include <string_view>

namespace Base {

class StringPool {
public:
    static const std::string* Intern(std::string_view text);
    // Distinct strings and the bytes they hold, for the memory report.
    static std::size_t Count();
    static std::size_t Bytes();
};

// A pooled string that reads as a const std::string&.
class Interned {
public:
    Interned() : text_(StringPool::Intern({})) {}
    Interned(std::string_view text) : text_(StringPool::Intern(text)) {}  // NOLINT: made from any string
    Interned(const std::string& text) : text_(StringPool::Intern(text)) {}  // NOLINT
    Interned(const char* text) : text_(StringPool::Intern(text)) {}  // NOLINT
    operator const std::string&() const { return *text_; }  // NOLINT: used where a string is
    operator std::string_view() const { return *text_; }  // NOLINT
    const std::string& str() const { return *text_; }
    const std::string* get() const { return text_; }
    bool empty() const { return text_->empty(); }
    std::size_t size() const { return text_->size(); }
    const char* c_str() const { return text_->c_str(); }
    friend bool operator==(const Interned& a, const Interned& b) { return a.text_ == b.text_; }
    friend bool operator==(const Interned& a, const std::string& b) { return *a.text_ == b; }

    friend std::string operator+(const Interned& a, const char* b) { return *a.text_ + b; }
    friend std::string operator+(const Interned& a, const std::string& b) { return *a.text_ + b; }
    friend std::string operator+(const Interned& a, const Interned& b) { return *a.text_ + *b.text_; }
    friend std::string operator+(const char* a, const Interned& b) { return a + *b.text_; }
    friend std::string operator+(const std::string& a, const Interned& b) { return a + *b.text_; }

private:
    const std::string* text_;
};

}  // namespace Base
