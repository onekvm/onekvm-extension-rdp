#include "input_dispatch.hpp"

namespace onekvm::rdp {
namespace {
constexpr auto kMotionInterval = std::chrono::microseconds(16667);
bool IsMotion(const HIDReport &report) {
  return report.kind == HIDReport::Kind::AbsoluteMouse && report.motion_only;
}
}

InputDispatcher::InputDispatcher(Sender sender, Failure failure, bool asynchronous)
    : sender_(std::move(sender)), failure_(std::move(failure)),
      asynchronous_(asynchronous) {
  if (asynchronous_) worker_ = std::thread([this] { Run(); });
}

InputDispatcher::~InputDispatcher() { Stop(); }

void InputDispatcher::Stop() {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
    reports_.clear();
  }
  changed_.notify_one();
  if (worker_.joinable()) worker_.join();
}

void InputDispatcher::Fail(std::string error) {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
    reports_.clear();
  }
  changed_.notify_one();
  failure_(std::move(error));
}

bool InputDispatcher::Submit(HIDReport report) {
  if (!asynchronous_) {
    {
      std::lock_guard lock(mutex_);
      if (stopping_) return false;
    }
    std::string error;
    if (sender_(report,error)) return true;
    Fail(std::move(error));
    return false;
  }
  {
    std::unique_lock lock(mutex_);
    if (stopping_) return false;
    if (IsMotion(report) && !reports_.empty() && IsMotion(reports_.back()) &&
        report.buttons == reports_.back().buttons) {
      reports_.back() = std::move(report);
    } else {
      if (reports_.size() >= kMaxQueuedReports) {
        // Fail the session rather than silently losing a release or blocking
        // its transport. The owner releases all held input after Stop().
        stopping_ = true;
        reports_.clear();
        lock.unlock();
        changed_.notify_one();
        failure_("RDP input queue is full");
        return false;
      }
      reports_.push_back(std::move(report));
    }
  }
  changed_.notify_one();
  return true;
}

void InputDispatcher::Run() {
  auto next_motion = std::chrono::steady_clock::now();
  std::unique_lock lock(mutex_);
  while (!stopping_) {
    changed_.wait(lock,[this] { return stopping_ || !reports_.empty(); });
    if (stopping_) break;
    // A barrier behind the pending move flushes it immediately, preserving
    // order without imposing a motion timer on clicks or keyboard input.
    if (reports_.size() == 1 && IsMotion(reports_.front()) &&
        std::chrono::steady_clock::now() < next_motion) {
      changed_.wait_until(lock,next_motion,[this] {
        return stopping_ || reports_.size() > 1;
      });
      if (stopping_) break;
    }
    auto report = std::move(reports_.front());
    reports_.pop_front();
    if (IsMotion(report)) next_motion = std::chrono::steady_clock::now()+kMotionInterval;
    lock.unlock();
    std::string error;
    if (!sender_(report,error)) { Fail(std::move(error)); return; }
    lock.lock();
  }
}

} // namespace onekvm::rdp
