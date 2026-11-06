#pragma once

#include <winpr/stream.h>
#include <array>
#include <cstddef>
#include <functional>
#include <mutex>

namespace onekvm::rdp {

// TLS carries a byte stream: complete TPKT PDUs can share a TLS write without
// changing their channel fragmentation, framing or negotiated capabilities.
class TransportBatch {
public:
  static constexpr std::size_t kCapacity = 64U << 10;
  using Writer = std::function<int(wStream *)>;
  explicit TransportBatch(Writer writer) : writer_(std::move(writer)) {}
  void Begin();
  int Write(wStream *stream);
  bool End();

private:
  bool Flush(); // mutex_ held
  Writer writer_;
  std::mutex mutex_;
  std::array<BYTE,kCapacity> bytes_{};
  std::size_t size_ = 0;
  bool batching_ = false, failed_ = false;
};

} // namespace onekvm::rdp
