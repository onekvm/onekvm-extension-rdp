#include "aac_encoder.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

#include <bit>

namespace onekvm::rdp {
namespace {
constexpr int kSampleRate = 48000;
constexpr int kFrameSamples = 1024;
constexpr int kStereoSamples = 2 * kFrameSamples;
constexpr std::uint64_t kUsecPerSecond = 1000000;
constexpr std::uint64_t kGapUsec = 100000;
constexpr unsigned kMaxInputFrames = kSampleRate * 120 / 1000;
} // namespace

AacEncoder::~AacEncoder() {
  Reset();
}

bool AacEncoder::Open() {
  const auto *codec = avcodec_find_encoder(AV_CODEC_ID_AAC);
  if (!codec) return false;
  context_ = avcodec_alloc_context3(codec);
  frame_ = av_frame_alloc();
  packet_ = av_packet_alloc();
  if (!context_ || !frame_ || !packet_) return false;

  context_->sample_rate = kSampleRate;
  context_->sample_fmt = AV_SAMPLE_FMT_FLTP;
  context_->bit_rate = 128000;
  context_->profile = AV_PROFILE_AAC_LOW;
  context_->time_base = {1, kSampleRate};
  av_channel_layout_default(&context_->ch_layout, 2);
  if (avcodec_open2(context_, codec, nullptr) < 0 ||
      context_->frame_size != kFrameSamples) return false;

  frame_->format = context_->sample_fmt;
  frame_->sample_rate = kSampleRate;
  frame_->nb_samples = kFrameSamples;
  return av_channel_layout_copy(&frame_->ch_layout, &context_->ch_layout) >= 0 &&
         av_frame_get_buffer(frame_, 0) >= 0;
}

void AacEncoder::Reset() {
  av_packet_free(&packet_);
  av_frame_free(&frame_);
  avcodec_free_context(&context_);
  pending_.clear();
  expected_pts_.reset();
  input_samples_ = 0;
  output_samples_ = 0;
}

bool AacEncoder::Encode(std::span<const std::uint8_t> pcm, unsigned channels,
                        std::uint64_t pts_usec, std::vector<AudioPacket> &packets) {
  if (channels != 1 && channels != 2) return false;
  const auto frame_bytes = channels * sizeof(std::int16_t);
  if (pcm.empty() || pcm.size() % frame_bytes != 0 ||
      pcm.size() / frame_bytes > kMaxInputFrames) return false;

  if (expected_pts_) {
    const auto expected = *expected_pts_;
    const auto gap = pts_usec > expected ? pts_usec - expected : expected - pts_usec;
    if (gap > kGapUsec) Reset();
  }
  if (!context_) {
    if (!Open()) {
      Reset();
      return false;
    }
    origin_pts_ = pts_usec;
  }
  expected_pts_ = pts_usec + pcm.size() / frame_bytes * kUsecPerSecond / kSampleRate;

  for (std::size_t offset = 0; offset < pcm.size(); offset += sizeof(std::int16_t)) {
    const auto bits = static_cast<std::uint16_t>(pcm[offset] | pcm[offset + 1] << 8);
    const auto sample = std::bit_cast<std::int16_t>(bits) / 32768.0f;
    pending_.push_back(sample);
    if (channels == 1) pending_.push_back(sample);
  }

  std::size_t used = 0;
  while (pending_.size() - used >= kStereoSamples) {
    if (av_frame_make_writable(frame_) < 0) {
      Reset();
      return false;
    }
    auto *left = reinterpret_cast<float *>(frame_->data[0]);
    auto *right = reinterpret_cast<float *>(frame_->data[1]);
    for (int sample = 0; sample < kFrameSamples; ++sample) {
      left[sample] = pending_[used++];
      right[sample] = pending_[used++];
    }
    frame_->pts = input_samples_;
    input_samples_ += kFrameSamples;
    if (avcodec_send_frame(context_, frame_) < 0) {
      Reset();
      return false;
    }
    for (;;) {
      const int status = avcodec_receive_packet(context_, packet_);
      if (status == AVERROR(EAGAIN)) break;
      if (status < 0) {
        Reset();
        return false;
      }
      packets.push_back({{packet_->data, packet_->data + packet_->size},
                         origin_pts_ + output_samples_ * kUsecPerSecond / kSampleRate});
      output_samples_ += kFrameSamples;
      av_packet_unref(packet_);
    }
  }
  pending_.erase(pending_.begin(), pending_.begin() + used);
  return true;
}

} // namespace onekvm::rdp
