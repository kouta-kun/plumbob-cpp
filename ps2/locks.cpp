// The C library's own locks (malloc, stdio, the environment and time zone), without kernel semaphores.
//
// libcglue waits on and signals a semaphore for each of them, two system calls round every allocation, though they are
// hardly ever contended. As in mutex.cpp: EE threads are not time-sliced, so an owner changed with interrupts off is
// enough; a contended lock sleeps and retries. Every function and static lock libcglue has is defined here, so none of
// its objects is linked.
#include <delaythread.h>
#include <kernel.h>
#include <sys/lock.h>
#include <cstdlib>

struct __lock {
    int owner;
    int count;
};

extern "C" {

struct __lock __lock___sfp_recursive_mutex, __lock___atexit_recursive_mutex, __lock___at_quick_exit_mutex,
    __lock___malloc_recursive_mutex, __lock___env_recursive_mutex, __lock___tz_mutex, __lock___dd_hash_mutex,
    __lock___arc4random_mutex;

}

namespace {

bool Take(__lock& lock, bool recursive) {
    const int self = GetThreadId();
    const int on = DIntr();
    bool taken = true;
    if (lock.count == 0) {
        lock.owner = self;
        lock.count = 1;
    } else if (recursive && lock.owner == self) {
        lock.count++;
    } else {
        taken = false;
    }
    if (on) EIntr();
    return taken;
}

// A delay, not a rotation, so that an owner of lower priority runs too.
void Wait(__lock& lock, bool recursive) {
    while (!Take(lock, recursive)) DelayThread(100);
}

void Release(__lock& lock) {
    const int on = DIntr();
    if (lock.count > 0) lock.count--;
    if (on) EIntr();
}

void Make(_LOCK_T* lock) { *lock = static_cast<_LOCK_T>(std::calloc(1, sizeof(__lock))); }

}  // namespace

extern "C" {

// libcglue's start-up writes its own lock's layout over the static ones; ours start out zeroed and need nothing.
void __locks_init(void) {}
void __locks_deinit(void) {}

void __retarget_lock_init(_LOCK_T* lock) { Make(lock); }
void __retarget_lock_init_recursive(_LOCK_T* lock) { Make(lock); }
void __retarget_lock_close(_LOCK_T lock) { std::free(lock); }
void __retarget_lock_close_recursive(_LOCK_T lock) { std::free(lock); }
void __retarget_lock_acquire(_LOCK_T lock) { Wait(*lock, false); }
void __retarget_lock_acquire_recursive(_LOCK_T lock) { Wait(*lock, true); }
int __retarget_lock_try_acquire(_LOCK_T lock) { return Take(*lock, false) ? 1 : 0; }
int __retarget_lock_try_acquire_recursive(_LOCK_T lock) { return Take(*lock, true) ? 1 : 0; }
void __retarget_lock_release(_LOCK_T lock) { Release(*lock); }
void __retarget_lock_release_recursive(_LOCK_T lock) { Release(*lock); }

}
