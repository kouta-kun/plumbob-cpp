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

// A mutex is its handle: the whole state is packed into the pointer's 32 bits, so that the thousands of control blocks
// cost no allocation each (and no malloc header). Bit 0 is set, which no destroyed handle (0) has, and bit 31 is clear,
// which every static initialiser (-1, -2, -3) has set. Every change is made with interrupts off.
namespace {

constexpr unsigned Used = 1;
constexpr unsigned KindAt = 1, OwnerAt = 3, WaitingAt = 11, CountAt = 19;  // 2, 8, 8 and 12 bits
constexpr unsigned MaxCount = 0xFFF;
static_assert(sizeof(pthread_mutex_t) == sizeof(unsigned));

struct Mutex {
    unsigned owner, count, kind, waiting;  // waiting: threads in pthread_mutex_lock, which a newcomer does not get ahead of
};

unsigned Pack(const Mutex& mutex) {
    return Used | mutex.kind << KindAt | mutex.owner << OwnerAt | mutex.waiting << WaitingAt | mutex.count << CountAt;
}

pthread_mutex_t Handle(unsigned bits) { return reinterpret_cast<pthread_mutex_t>(bits); }

// Runs change on the state behind a handle, a static initialiser becoming one at first use.
template <class Change>
int With(pthread_mutex_t* handle, Change change) {
    const int on = DIntr();
    unsigned bits = reinterpret_cast<unsigned>(*handle);
    int result = EINVAL;
    if (bits != 0) {
        Mutex mutex;
        if (bits >= 0xFFFFFFFDu) {
            mutex = {0, 0, bits == 0xFFFFFFFEu ? unsigned{PTHREAD_MUTEX_RECURSIVE}
                                : bits == 0xFFFFFFFDu ? unsigned{PTHREAD_MUTEX_ERRORCHECK} : unsigned{PTHREAD_MUTEX_NORMAL}, 0};
        } else {
            mutex = {bits >> OwnerAt & 0xFF, bits >> CountAt & MaxCount, bits >> KindAt & 3, bits >> WaitingAt & 0xFF};
        }
        result = change(mutex);
        *handle = Handle(Pack(mutex));
    }
    if (on) EIntr();
    return result;
}

// 0 when taken, else EBUSY, EDEADLK or EAGAIN.
int Take(pthread_mutex_t* handle, unsigned self, bool waited) {
    return With(handle, [=](Mutex& mutex) {
        if (mutex.count == 0 && (waited || mutex.waiting == 0)) {
            mutex.owner = self;
            mutex.count = 1;
        } else if (mutex.count == 0 || mutex.owner != self || mutex.kind == PTHREAD_MUTEX_NORMAL) {
            return EBUSY;
        } else if (mutex.kind == PTHREAD_MUTEX_RECURSIVE) {
            if (mutex.count == MaxCount) return EAGAIN;
            mutex.count++;
        } else {
            return EDEADLK;
        }
        return 0;
    });
}

unsigned Self() { return static_cast<unsigned>(GetThreadId()) & 0xFF; }  // the kernel has 256 threads

}  // namespace

extern "C" {

int pthread_mutex_init(pthread_mutex_t* handle, const pthread_mutexattr_t* attributes) {
    int kind = PTHREAD_MUTEX_NORMAL;
    if (attributes) pthread_mutexattr_gettype(const_cast<pthread_mutexattr_t*>(attributes), &kind);
    *handle = Handle(Pack({0, 0, static_cast<unsigned>(kind) & 3, 0}));
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t* handle) {
    const unsigned bits = reinterpret_cast<unsigned>(*handle);
    if (bits == 0) return EINVAL;
    if (bits < 0xFFFFFFFDu && (bits >> CountAt & MaxCount) != 0) return EBUSY;
    *handle = nullptr;
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t* handle) { return Take(handle, Self(), false); }

int pthread_mutex_lock(pthread_mutex_t* handle) {
    const unsigned self = Self();
    int result = Take(handle, self, false);
    if (result != EBUSY) return result;
    // A thread that releases and takes again without ever blocking in between would otherwise keep it for good: waking
    // a waiter of the same priority does not preempt it.
    const auto count = [handle](int by) {
        With(handle, [by](Mutex& mutex) {
            mutex.waiting += by;
            return 0;
        });
    };
    count(1);
    do DelayThread(100);
    while ((result = Take(handle, self, true)) == EBUSY);
    count(-1);
    return result;
}

int pthread_mutex_unlock(pthread_mutex_t* handle) {
    const unsigned self = Self();
    return With(handle, [self](Mutex& mutex) {
        if (mutex.count == 0 || (mutex.kind != PTHREAD_MUTEX_NORMAL && mutex.owner != self)) return EPERM;
        mutex.count--;
        return 0;
    });
}

}  // extern "C"
