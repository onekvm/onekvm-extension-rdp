#include "input_dispatch.hpp"

#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>

using namespace onekvm::rdp;
using namespace std::chrono_literals;

namespace {
HIDReport Move(std::uint16_t x,std::uint16_t buttons=0) {
  HIDReport report;
  report.kind=HIDReport::Kind::AbsoluteMouse;
  report.x=x;report.buttons=buttons;report.motion_only=true;
  return report;
}
HIDReport Button(std::uint16_t buttons,std::uint16_t x) {
  auto report=Move(x,buttons);report.motion_only=false;return report;
}
HIDReport Key(std::uint8_t usage) {
  HIDReport report;
  if (usage) report.keys.push_back(usage);
  return report;
}
struct Sink {
  std::mutex mutex;
  std::condition_variable changed;
  bool blocked=true,entered=false,fail=false;
  std::vector<HIDReport> reports;
  std::vector<std::string> errors;
  bool Send(const HIDReport &report,std::string &error) {
    std::unique_lock lock(mutex);
    entered=true;changed.notify_all();
    changed.wait(lock,[&] { return !blocked; });
    if (fail) { error="HID unavailable";return false; }
    reports.push_back(report);changed.notify_all();return true;
  }
  void Failed(std::string error) {
    std::lock_guard lock(mutex);errors.push_back(std::move(error));changed.notify_all();
  }
  void WaitEntered() {
    std::unique_lock lock(mutex);
    assert(changed.wait_for(lock,3s,[&] { return entered; }));
  }
  void Unblock() {
    std::lock_guard lock(mutex);blocked=false;changed.notify_all();
  }
  void WaitReports(std::size_t count) {
    std::unique_lock lock(mutex);
    assert(changed.wait_for(lock,3s,[&] { return reports.size()>=count; }));
  }
};
}

int main() {
  {
    Sink sink;
    InputDispatcher input([&](auto &r,auto &e) { return sink.Send(r,e); },
                          [&](auto e) { sink.Failed(std::move(e)); });
    assert(input.Submit(Move(1)));sink.WaitEntered();
    // A blocked HTTP sink cannot block the transport or retain stale motion.
    // Crossing keyboard/button/wheel barriers must preserve every edge.
    for (unsigned i=2;i<=10000;++i) assert(input.Submit(Move(i)));
    assert(input.Submit(Key(4)));
    assert(input.Submit(Button(1,10001)));
    for (unsigned i=10002;i<=20000;++i) assert(input.Submit(Move(i,1)));
    HIDReport wheel;wheel.kind=HIDReport::Kind::RelativeMouse;wheel.buttons=1;wheel.wheel=1;
    assert(input.Submit(wheel));
    assert(input.Submit(Button(0,20000)));
    assert(input.Submit(Key(0)));
    sink.Unblock();sink.WaitReports(8);input.Stop();
    assert(sink.errors.empty());assert(sink.reports.size()==8);
    assert(sink.reports[0].x==1);
    assert(sink.reports[1].x==10000 && sink.reports[1].motion_only);
    assert(sink.reports[2].keys==std::vector<std::uint8_t>{4});
    assert(sink.reports[3].buttons==1 && !sink.reports[3].motion_only);
    assert(sink.reports[4].buttons==1 && sink.reports[4].x==20000);
    assert(sink.reports[5].kind==HIDReport::Kind::RelativeMouse && sink.reports[5].wheel==1);
    assert(sink.reports[6].buttons==0 && !sink.reports[6].motion_only);
    assert(sink.reports[7].kind==HIDReport::Kind::Keyboard && sink.reports[7].keys.empty());
    assert(!input.Submit(Key(4)));
  }
  {
    Sink sink;
    InputDispatcher input([&](auto &r,auto &e) { return sink.Send(r,e); },
                          [&](auto e) { sink.Failed(std::move(e)); });
    assert(input.Submit(Key(4)));sink.WaitEntered();
    for (std::size_t i=0;i<InputDispatcher::kMaxQueuedReports;++i)
      assert(input.Submit(Button(i%2,0)));
    assert(!input.Submit(Key(0)));
    assert(sink.errors==std::vector<std::string>{"RDP input queue is full"});
    assert(!input.Submit(Key(4)));
    sink.Unblock();input.Stop();
    // Overflow cancels pending actions; the owner can now release all input
    // without a queued press arriving afterwards.
    assert(sink.reports.size()==1 && sink.reports[0].keys==std::vector<std::uint8_t>{4});
  }
  {
    Sink sink;sink.fail=true;sink.blocked=false;
    InputDispatcher input([&](auto &r,auto &e) { return sink.Send(r,e); },
                          [&](auto e) { sink.Failed(std::move(e)); });
    assert(input.Submit(Key(4)));
    {
      std::unique_lock lock(sink.mutex);
      assert(sink.changed.wait_for(lock,3s,[&] { return !sink.errors.empty(); }));
    }
    assert(!input.Submit(Key(0)));input.Stop();
    assert(sink.errors==std::vector<std::string>{"HID unavailable"});
  }
}
