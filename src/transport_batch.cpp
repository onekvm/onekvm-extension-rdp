#include "transport_batch.hpp"
#include <cstring>
#include <limits>

namespace onekvm::rdp {

void TransportBatch::Begin() {
  std::lock_guard lock(mutex_);
  batching_ = true;
}

bool TransportBatch::Flush() {
  if (failed_) return false;
  if (!size_) return true;
  wStream stream{};
  Stream_StaticInit(&stream,bytes_.data(),size_);
  Stream_Seek(&stream,size_);
  // The stock synchronous writer borrows the stream with AddRef/Release.
  // StaticInit retains its initial reference and ownership of neither buffer.
  failed_ = writer_(&stream)<0;
  size_=0;
  return !failed_;
}

int TransportBatch::Write(wStream *stream) {
  std::lock_guard lock(mutex_);
  if (failed_ || !stream) return -1;
  const auto length=Stream_GetPosition(stream);
  if (length>static_cast<std::size_t>(std::numeric_limits<int>::max())) return -1;
  if (!batching_ || length>kCapacity) {
    if (!Flush()) return -1;
    const auto result=writer_(stream);
    if (result<0) failed_=true;
    return result;
  }
  if (length>kCapacity-size_ && !Flush()) return -1;
  std::memcpy(bytes_.data()+size_,Stream_Buffer(stream),length);
  size_+=length;
  if (size_==kCapacity && !Flush()) return -1;
  return static_cast<int>(length);
}

bool TransportBatch::End() {
  std::lock_guard lock(mutex_);
  batching_=false;
  return Flush();
}

} // namespace onekvm::rdp
