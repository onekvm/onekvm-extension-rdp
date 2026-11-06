#include "transport_batch.hpp"
#include <cassert>
#include <vector>

using namespace onekvm::rdp;

int main() {
  std::vector<BYTE> output;
  std::vector<std::size_t> writes;
  TransportBatch batch([&](wStream *stream) {
    const auto length=Stream_GetPosition(stream);
    // Match the default FreeRDP writer's borrowing and position changes.
    Stream_AddRef(stream);
    output.insert(output.end(),Stream_Buffer(stream),Stream_Buffer(stream)+length);
    writes.push_back(length);
    Stream_ResetPosition(stream);Stream_Seek(stream,length);
    Stream_Release(stream);
    return static_cast<int>(length);
  });
  auto send=[&](std::size_t size,BYTE value) {
    std::vector<BYTE> bytes(size,value);
    wStream stream{};Stream_StaticInit(&stream,bytes.data(),bytes.size());
    Stream_Seek(&stream,bytes.size());
    return batch.Write(&stream);
  };
  assert(send(3,1)==3 && writes==std::vector<std::size_t>{3});
  batch.Begin();
  assert(send(1600,2)==1600);
  assert(send(1600,3)==1600);
  assert(writes.size()==1); // no per-fragment TLS writes
  assert(batch.End());
  assert((writes==std::vector<std::size_t>{3,3200}));
  assert(output[3]==2 && output[1602]==2 && output[1603]==3 && output.back()==3);
  assert(batch.End() && writes.size()==2); // empty flush
  batch.Begin();
  assert(send(TransportBatch::kCapacity-1,4)>0);
  assert(send(2,5)==2); // flush before exceeding bounded buffer
  assert(writes.back()==TransportBatch::kCapacity-1);
  assert(send(TransportBatch::kCapacity+1,6)>0); // oversized PDU stays ordered
  assert(writes[writes.size()-2]==2 && writes.back()==TransportBatch::kCapacity+1);
  assert(batch.End());
  batch.Begin();
  assert(send(TransportBatch::kCapacity,7)>0);
  assert(writes.back()==TransportBatch::kCapacity && batch.End());
  assert(send(1,8)==1 && writes.back()==1); // outside batch never waits

  unsigned attempts=0;
  TransportBatch failed([&](wStream *) { ++attempts;return -1; });
  wStream stream{};BYTE byte=0;Stream_StaticInit(&stream,&byte,1);Stream_Seek(&stream,1);
  failed.Begin();assert(failed.Write(&stream)==1);
  assert(!failed.End() && attempts==1);
  assert(failed.Write(&stream)==-1 && !failed.End() && attempts==1);
}
