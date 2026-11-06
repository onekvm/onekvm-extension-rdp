#pragma once
#include <algorithm>
#include <cstdint>

namespace onekvm::rdp {
// Count frame IDs, rather than ACK messages: clients may acknowledge a batch
// and may explicitly suspend acknowledgements while continuing to decode.
class FrameWindow {
public:
  explicit FrameWindow(std::uint32_t initial=0) : sent_(initial),ack_(initial) {}
  void SetLimit(std::uint32_t negotiated) { limit_=std::clamp(negotiated,8U,64U); }
  void Sent(std::uint32_t frame) { sent_=frame; }
  void Acknowledge(std::uint32_t frame,bool suspended) {
    // Ignore stale/future IDs; unsigned distances also handle ID wraparound.
    if (frame-ack_ > sent_-ack_) return;
    ack_=frame;suspended_=suspended;
  }
  bool CanSend() const { return suspended_ || sent_-ack_<limit_; }
  std::uint32_t InFlight() const { return sent_-ack_; }
  bool Suspended() const { return suspended_; }
private:
  std::uint32_t sent_=0,ack_=0,limit_=8;
  bool suspended_=false;
};
}
