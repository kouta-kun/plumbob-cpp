// PCSX2's host: drive answers "not owner" (EPERM) for a path that is not there; std::filesystem needs ENOENT.
#include <sys/stat.h>

#include <cerrno>

// libstdc++ reads *__errno(); with _EE the headers give programs a different `errno`.
extern "C" int* __errno(void);

extern "C" int __real_stat(const char* path, struct stat* out);
extern "C" int __real_lstat(const char* path, struct stat* out);

extern "C" int __wrap_stat(const char* path, struct stat* out) {
    const int result = __real_stat(path, out);
    if (result != 0 && *__errno() == EPERM) *__errno() = ENOENT;
    return result;
}

extern "C" int __wrap_lstat(const char* path, struct stat* out) {
    const int result = __real_lstat(path, out);
    if (result != 0 && *__errno() == EPERM) *__errno() = ENOENT;
    return result;
}
