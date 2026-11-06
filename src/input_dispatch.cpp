#include "input_dispatch.hpp"
#include <cerrno>
#include <cstring>
#include <optional>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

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
  if (asynchronous_) {
    wake_fd_=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    if (wake_fd_<0) {
      stopping_=true;failure_(std::string("create RDP input event: ")+std::strerror(errno));
      return;
    }
    worker_ = std::thread([this] { Run(); });
  }
}

InputDispatcher::~InputDispatcher() { Stop(); }

void InputDispatcher::Stop() {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
    reports_.clear();
  }
  Notify();
  if (worker_.joinable()) worker_.join();
  if (wake_fd_>=0) { close(wake_fd_);wake_fd_=-1; }
}

void InputDispatcher::Notify() {
  if (wake_fd_<0) return;
  const std::uint64_t value=1;
  ssize_t result;
  do { result=write(wake_fd_,&value,sizeof(value)); } while (result<0 && errno==EINTR);
}

void InputDispatcher::Fail(std::string error) {
  {
    std::lock_guard lock(mutex_);
    stopping_ = true;
    reports_.clear();
  }
  Notify();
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
        Notify();
        failure_("RDP input queue is full");
        return false;
      }
      reports_.push_back(std::move(report));
      lock.unlock();
      Notify();
    }
  }
  return true;
}

void InputDispatcher::Run() {
  auto next_motion = std::chrono::steady_clock::now();
  for (;;) {
    std::optional<HIDReport> report;
    int timeout=-1;
    {
      std::lock_guard lock(mutex_);
      if (stopping_) return;
      std::uint64_t notifications=0;
      while (read(wake_fd_,&notifications,sizeof(notifications))>0) {}
      if (!reports_.empty()) {
        const auto now=std::chrono::steady_clock::now();
        // A barrier flushes preceding motion immediately. Only a lone move
        // waits for cadence. poll uses a rounded-up, recomputed deadline,
        // avoiding timed-condition-variable failures on musl/RISC-V.
        if (reports_.size()==1 && IsMotion(reports_.front()) && now<next_motion) {
          timeout=static_cast<int>(std::chrono::ceil<std::chrono::milliseconds>(next_motion-now).count());
        } else {
          report=std::move(reports_.front());reports_.pop_front();
          if (IsMotion(*report)) next_motion=now+kMotionInterval;
        }
      }
    }
    if (report) {
      std::string error;
      if (!sender_(*report,error)) { Fail(std::move(error));return; }
      continue;
    }
    pollfd wake{wake_fd_,POLLIN,0};
    const auto result=poll(&wake,1,timeout);
    if (result<0 && errno==EINTR) continue;
    if (result<0 || (wake.revents&(POLLERR|POLLHUP|POLLNVAL))) {
      Fail("RDP input wake failed");return;
    }
  }
}

} // namespace onekvm::rdp
