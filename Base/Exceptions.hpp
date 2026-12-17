#pragma once

#include <stdexcept>
#include <string>

// The .NET exception types the C# code throws and catches, in the same hierarchy.
namespace Base {

class Exception : public std::runtime_error {
public:
    explicit Exception(const std::string& message) : std::runtime_error(message) {}
};

#define BASE_EXCEPTION(Name, Parent)        \
    class Name : public Parent {            \
    public:                                 \
        using Parent::Parent;               \
    }

BASE_EXCEPTION(ArgumentException, Exception);
BASE_EXCEPTION(ArgumentNullException, ArgumentException);
BASE_EXCEPTION(ArgumentOutOfRangeException, ArgumentException);
BASE_EXCEPTION(FormatException, Exception);
BASE_EXCEPTION(IOException, Exception);
BASE_EXCEPTION(EndOfStreamException, IOException);
BASE_EXCEPTION(FileNotFoundException, IOException);
BASE_EXCEPTION(DirectoryNotFoundException, IOException);
BASE_EXCEPTION(InvalidDataException, Exception);
BASE_EXCEPTION(InvalidOperationException, Exception);
BASE_EXCEPTION(NotSupportedException, Exception);
BASE_EXCEPTION(KeyNotFoundException, Exception);
BASE_EXCEPTION(IndexOutOfRangeException, Exception);
BASE_EXCEPTION(OverflowException, Exception);

#undef BASE_EXCEPTION

}  // namespace Base
