#include "aac_encoder.hpp"

#include <array>
#include <cassert>

using onekvm::rdp::AacEncoder;
using onekvm::rdp::AudioPacket;

int main() {
  AacEncoder mono_encoder;
  AacEncoder stereo_encoder;
  std::vector<AudioPacket> mono_packets, stereo_packets;
  std::array<std::uint8_t, 960 * 2> mono{};
  std::array<std::uint8_t, 960 * 4> stereo{};
  for (std::size_t i = 0; i < 960; ++i) {
    mono[i * 2 + 1] = stereo[i * 4 + 1] = stereo[i * 4 + 3] = i % 23;
  }

  assert(!mono_encoder.Encode({mono.data(), mono.size() - 1}, 1, 0, mono_packets));
  for (int period = 0; period < 4; ++period) {
    const auto pts = 1000000 + 20000 * period;
    assert(mono_encoder.Encode(mono, 1, pts, mono_packets));
    assert(stereo_encoder.Encode(stereo, 2, pts, stereo_packets));
    if (period == 0) assert(mono_packets.empty());
  }
  assert(mono_packets.size() == 2);
  assert(mono_packets.size() == stereo_packets.size());
  assert(mono_packets[0].pts_usec == 1000000);
  assert(mono_packets[1].pts_usec == 1021333);
  for (std::size_t i = 0; i < mono_packets.size(); ++i) {
    assert(!mono_packets[i].bytes.empty());
    assert(mono_packets[i].bytes == stereo_packets[i].bytes);
  }

  mono_packets.clear();
  for (int period = 0; period < 3; ++period) {
    assert(mono_encoder.Encode(mono, 1, 2000000 + 20000 * period, mono_packets));
  }
  assert(mono_packets.size() == 1 && mono_packets[0].pts_usec == 2000000);
}
