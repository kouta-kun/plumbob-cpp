// The pthread mutex, without a kernel semaphore.
//
// std::mutex holds one, and so does every shared_ptr control block (the R5900 has no atomic instructions, so libstdc++
// counts references under a lock). pthread-embedded gives each mutex a semaphore, of which the EE kernel has 256. EE
// threads are not time-sliced, so a flag changed with interrupts off is enough; a contended lock sleeps and retries,
// which also lets a lower-priority owner run.
#include <delaythread.h>
#include <errno.h>
#include <kernel.h>
#include <pthread.h>
#include <cstdlib>

namespace {

struct Mutex {
    int owner;
    int count;
    int kind;
    int waiting;  // threads in pthread_mutex_lock, which a newcomer does not get ahead of
};

// The object behind a handle; a static initialiser (-1, -2, -3) gets one at first use.
Mutex* Object(pthread_mutex_t* handle) {
    const long value = reinterpret_cast<long>(*handle);
    if (value > 0 || value < -3) return reinterpret_cast<Mutex*>(*handle);
    if (value == 0) return nullptr;
    auto* made = static_cast<Mutex*>(std::malloc(sizeof(Mutex)));
    if (!made) return nullptr;
    *made = {0, 0, value == -2 ? PTHREAD_MUTEX_RECURSIVE : value == -3 ? PTHREAD_MUTEX_ERRORCHECK : PTHREAD_MUTEX_NORMAL, 0};
    const int on = DIntr();
    if (reinterpret_cast<long>(*handle) == value) {
        *handle = reinterpret_cast<pthread_mutex_t>(made);
    } else {
        std::free(made);
        made = reinterpret_cast<Mutex*>(*handle);
    }
    if (on) EIntr();
    return made;
}

// 0 when taken, else EBUSY or EDEADLK.
int Take(Mutex& mutex, bool waited) {
    const int self = GetThreadId();
    const int on = DIntr();
    int result = 0;
    if (mutex.count == 0 && (waited || mutex.waiting == 0)) {
        mutex.owner = self;
        mutex.count = 1;
    } else if (mutex.count == 0 || mutex.owner != self || mutex.kind == PTHREAD_MUTEX_NORMAL) {
        result = EBUSY;
    } else if (mutex.kind == PTHREAD_MUTEX_RECURSIVE) {
        mutex.count++;
    } else {
        result = EDEADLK;
    }
    if (on) EIntr();
    return result;
}

}  // namespace

extern "C" {

int pthread_mutex_init(pthread_mutex_t* handle, const pthread_mutexattr_t* attributes) {
    int kind = PTHREAD_MUTEX_NORMAL;
    if (attributes) pthread_mutexattr_gettype(const_cast<pthread_mutexattr_t*>(attributes), &kind);
    auto* made = static_cast<Mutex*>(std::malloc(sizeof(Mutex)));
    if (!made) return ENOMEM;
    *made = {0, 0, kind, 0};
    *handle = reinterpret_cast<pthread_mutex_t>(made);
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t* handle) {
    const long value = reinterpret_cast<long>(*handle);
    if (value == 0) return EINVAL;
    if (value < -3 || value > 0) {
        auto* mutex = reinterpret_cast<Mutex*>(*handle);
        if (mutex->count != 0) return EBUSY;
        std::free(mutex);
    }
    *handle = nullptr;
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t* handle) {
    Mutex* mutex = Object(handle);
    return mutex ? Take(*mutex, false) : EINVAL;
}

int pthread_mutex_lock(pthread_mutex_t* handle) {
    Mutex* mutex = Object(handle);
    if (!mutex) return EINVAL;
    int result = Take(*mutex, false);
    if (result != EBUSY) return result;
    // A thread that releases and takes again without ever blocking in between would otherwise keep it for good: waking
    // a waiter of the same priority does not preempt it.
    const auto count = [mutex](int by) {
        const int on = DIntr();
        mutex->waiting += by;
        if (on) EIntr();
    };
    count(1);
    do DelayThread(100);
    while ((result = Take(*mutex, true)) == EBUSY);
    count(-1);
    return result;
}

int pthread_mutex_unlock(pthread_mutex_t* handle) {
    Mutex* mutex = Object(handle);
    if (!mutex) return EINVAL;
    const int on = DIntr();
    int result = 0;
    if (mutex->count == 0 || (mutex->kind != PTHREAD_MUTEX_NORMAL && mutex->owner != GetThreadId())) result = EPERM;
    else mutex->count--;
    if (on) EIntr();
    return result;
}

}  // extern "C"
