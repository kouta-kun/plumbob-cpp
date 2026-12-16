#include "SimsSimulation/InputWaiter.hpp"

#include <chrono>
#include <iostream>
#include <thread>

namespace SimsSimulation {

bool LineChannel::Write(std::string line) {
    std::unique_lock lock(sync_);
    room_.wait(lock, [&] { return completed_ || lines_.size() < Capacity; });
    if (completed_) return false;
    lines_.push_back(std::move(line));
    arrived_.notify_all();
    return true;
}

bool LineChannel::TryWrite(const std::string& line) {
    std::lock_guard lock(sync_);
    if (completed_ || lines_.size() >= Capacity) return false;
    lines_.push_back(line);
    arrived_.notify_all();
    return true;
}

void LineChannel::Complete() {
    std::lock_guard lock(sync_);
    completed_ = true;
    arrived_.notify_all();
    room_.notify_all();
}

std::optional<std::string> LineChannel::TryRead() {
    std::lock_guard lock(sync_);
    if (lines_.empty()) return std::nullopt;
    auto line = std::move(lines_.front());
    lines_.pop_front();
    room_.notify_one();
    return line;
}

bool LineChannel::HasLine() {
    std::lock_guard lock(sync_);
    return !lines_.empty();
}

bool LineChannel::Completed() {
    std::lock_guard lock(sync_);
    return completed_ && lines_.empty();
}

void LineChannel::Wait(int milliseconds) {
    std::unique_lock lock(sync_);
    arrived_.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return completed_ || !lines_.empty(); });
}

bool LineChannel::WaitToRead() {
    std::unique_lock lock(sync_);
    arrived_.wait(lock, [&] { return completed_ || !lines_.empty(); });
    return !lines_.empty();
}

std::shared_ptr<LineChannel> LineChannel::FromStandardInput() {
    auto channel = std::make_shared<LineChannel>();
    std::thread([channel] {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() > 65'536) line = R"({"op":"invalidOversizedRequest"})";
            if (!channel->Write(std::move(line))) break;
        }
        channel->Complete();
    }).detach();
    return channel;
}

}  // namespace SimsSimulation
