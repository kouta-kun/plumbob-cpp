#pragma once

// InputWaiter.cs and the input channel it waits on: request lines from another thread, at most 128 queued.
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace SimsSimulation {

class LineChannel {
public:
    static constexpr std::size_t Capacity = 128;

    // Blocks while the channel is full; returns false once it is completed.
    bool Write(std::string line);
    // Takes the line unless the channel is full or completed.
    bool TryWrite(const std::string& line);
    void Complete();
    std::optional<std::string> TryRead();
    bool HasLine();
    // Completed and drained.
    bool Completed();
    // Returns when a line is waiting, the channel is completed, or the time is up.
    void Wait(int milliseconds);
    // Blocks until there is a line (true) or the channel is completed and drained (false).
    bool WaitToRead();

    // The standard input, read by a detached thread. An oversized line becomes an invalid request.
    static std::shared_ptr<LineChannel> FromStandardInput();

private:
    std::mutex sync_;
    std::condition_variable arrived_;
    std::condition_variable room_;
    std::deque<std::string> lines_;
    bool completed_ = false;
};

}  // namespace SimsSimulation
