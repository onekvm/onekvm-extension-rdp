#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

struct AVCodecContext;
struct AVFrame;
struct AVPacket;

namespace onekvm::rdp {

struct AudioPacket {
  std::vector<std::uint8_t> bytes;
  std::uint64_t pts_usec;
};

class AacEncoder {
public:
  AacEncoder() = default;
  ~AacEncoder();

  AacEncoder(const AacEncoder &) = delete;
  AacEncoder &operator=(const AacEncoder &) = delete;

  bool Encode(std::span<const std::uint8_t> pcm, unsigned channels,
              std::uint64_t pts_usec, std::vector<AudioPacket> &packets);

private:
  bool Open();
  void Reset();

  AVCodecContext *context_ = nullptr;
  AVFrame *frame_ = nullptr;
  AVPacket *packet_ = nullptr;
  std::vector<float> pending_;
  std::optional<std::uint64_t> expected_pts_;
  std::uint64_t origin_pts_ = 0;
  std::int64_t input_samples_ = 0;
  std::uint64_t output_samples_ = 0;
};

} // namespace onekvm::rdp
