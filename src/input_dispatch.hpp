#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace onekvm::rdp {

struct HIDReport {
  enum class Kind { Keyboard, AbsoluteMouse, RelativeMouse };
  Kind kind = Kind::Keyboard;
  std::uint8_t modifiers = 0;
  std::vector<std::uint8_t> keys;
  std::uint16_t buttons = 0, x = 0, y = 0;
  std::int8_t wheel = 0;
  bool motion_only = false;
};

// Only the worker waits for the HID API. Adjacent motion reports may replace
// each other, but keyboard, button and wheel reports are ordering barriers.
class InputDispatcher {
public:
  using Sender = std::function<bool(const HIDReport &, std::string &)>;
  using Failure = std::function<void(std::string)>;
  static constexpr std::size_t kMaxQueuedReports = 128;

  InputDispatcher(Sender sender, Failure failure, bool asynchronous = true);
  ~InputDispatcher();
  InputDispatcher(const InputDispatcher &) = delete;
  InputDispatcher &operator=(const InputDispatcher &) = delete;

  bool Submit(HIDReport report);
  // Cancel pending actions and finish the in-flight report before the owner
  // sends neutral reports and destroys its HID connection.
  void Stop();

private:
  void Run();
  void Fail(std::string error);
  Sender sender_;
  Failure failure_;
  const bool asynchronous_;
  std::mutex mutex_;
  std::condition_variable changed_;
  std::deque<HIDReport> reports_;
  bool stopping_ = false;
  std::thread worker_;
};

} // namespace onekvm::rdp
