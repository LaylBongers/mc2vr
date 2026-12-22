// A 10 s window of counters owned by one thread (the writer), reported from
// that thread: the report poller (debug/render_dump.cpp) only asks; the writer
// hands the window over at its next take() and logs it there. So the counters
// (floats, maxima, structs) need no atomics, and the report may read the
// writer's other state. A window asked for while the writer doesn't run (a
// pause, a load) is logged when it runs again.
#pragma once

#include <atomic>

namespace mc2vr {

template <class W>
class WindowReport {
public:
    W w{};  // the writer's thread only

    // Poller: ask for the window.
    void request() { want_.store(true, std::memory_order_release); }

    // Writer, at a point it owns (once a frame): if asked, moves the window
    // into *out, starts a new one and returns true.
    bool take(W *out)
    {
        if (!want_.load(std::memory_order_relaxed) || !want_.exchange(false, std::memory_order_acquire)) return false;
        *out = w;
        w = W{};
        return true;
    }

private:
    std::atomic<bool> want_{false};
};

} // namespace mc2vr
