#include "camera.hpp"

#include <freerdp/channels/rdpecam.h>
#include <freerdp/channels/wtsvc.h>
#include <json-c/json.h>
#include <winpr/error.h>
#include <winpr/wtsapi.h>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <iostream>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace onekvm::rdp {
namespace {

using Clock = std::chrono::steady_clock;
using Bytes = std::span<const BYTE>;
using namespace std::chrono_literals;
constexpr std::size_t kMaxFrame = 460800;
constexpr std::size_t kMaxControl = 64 * 1024;
constexpr BYTE kProtocolVersion = 2;

std::uint32_t ReadLE32(const BYTE *b) {
  return std::uint32_t(b[0]) | std::uint32_t(b[1]) << 8 |
         std::uint32_t(b[2]) << 16 | std::uint32_t(b[3]) << 24;
}

std::uint32_t ReadBE(Bytes bytes) {
  std::uint32_t value = 0;
  for (BYTE byte : bytes) value = (value << 8) | byte;
  return value;
}

void AppendBE(std::vector<BYTE> &out, std::uint64_t value, unsigned size) {
  for (unsigned byte = size; byte > 0; --byte)
    out.push_back(static_cast<BYTE>(value >> ((byte - 1) * 8)));
}

struct Channel {
  HANDLE handle = nullptr;
  Clock::time_point deadline;

  ~Channel() { Close(); }

  void Close() {
    if (handle) WTSVirtualChannelClose(handle);
    handle = nullptr;
  }

  void Open(HANDLE manager, const std::string &name) {
    DWORD size = 0;
    LPSTR data = nullptr;
    if (!WTSQuerySessionInformationA(manager, WTS_CURRENT_SESSION, WTSSessionId, &data, &size))
      return;
    if (size == sizeof(DWORD)) {
      DWORD session = 0;
      std::memcpy(&session, data, sizeof(session));
      auto channel_name = name;
      handle = WTSVirtualChannelOpenEx(session, channel_name.data(), WTS_CHANNEL_OPTION_DYNAMIC);
      deadline = Clock::now() + 5s;
    }
    WTSFreeMemory(data);
  }

  bool Ready() const {
    void *data = nullptr;
    DWORD size = 0;
    if (!WTSVirtualChannelQuery(handle, WTSVirtualChannelReady, &data, &size)) return false;
    const bool ready = size == sizeof(BOOL) && *static_cast<const BOOL *>(data);
    WTSFreeMemory(data);
    return ready;
  }

  HANDLE Event() const {
    if (!handle) return nullptr;
    void *data = nullptr;
    DWORD size = 0;
    if (!WTSVirtualChannelQuery(handle, WTSVirtualEventHandle, &data, &size)) return nullptr;
    const auto event = size == sizeof(HANDLE) ? *static_cast<const HANDLE *>(data) : nullptr;
    WTSFreeMemory(data);
    return event;
  }

  bool Read(std::vector<BYTE> &data, std::size_t limit) const {
    ULONG size = 0;
    data.clear();
    SetLastError(ERROR_SUCCESS);
    if (!WTSVirtualChannelRead(handle, 0, nullptr, 0, &size))
      return GetLastError() == ERROR_NO_DATA;
    if (size > limit) return false;
    if (!size) return true;
    data.resize(size);
    ULONG read = 0;
    return WTSVirtualChannelRead(handle, 0, reinterpret_cast<char *>(data.data()), size, &read) &&
           read == size;
  }

  bool Send(BYTE version, BYTE type, Bytes payload = {}) const {
    std::vector<BYTE> data{version, type};
    data.insert(data.end(), payload.begin(), payload.end());
    const auto length = static_cast<ULONG>(data.size());
    ULONG written = 0;
    return WTSVirtualChannelWrite(handle, reinterpret_cast<char *>(data.data()), length, &written) &&
           written == length;
  }
};

struct Format {
  std::uint16_t width = 0, height = 0, fps = 0;
  bool operator==(const Format &) const = default;
};

bool ValidDeviceChannel(std::string_view name) {
  // The client supplies the camera's unique dynamic channel name.
  return !name.empty() && name.size() <= 255 &&
         !name.starts_with("Microsoft::") && name != RDPECAM_CONTROL_DVC_CHANNEL_NAME &&
         std::all_of(name.begin(), name.end(), [](unsigned char c) {
           return c >= 0x21 && c <= 0x7e && c != ':';
         });
}

std::string DeviceChannel(Bytes payload, bool added) {
  if (added) {
    std::size_t offset = 0;
    while (offset + 1 < payload.size() && (payload[offset] || payload[offset + 1]))
      offset += 2;
    if (offset + 2 >= payload.size()) return {};
    payload = payload.subspan(offset + 2);
  }
  if (payload.size() < 2 || payload.back() != 0 ||
      std::find(payload.begin(), payload.end() - 1, BYTE{0}) != payload.end() - 1)
    return {};
  const std::string_view name(reinterpret_cast<const char *>(payload.data()), payload.size() - 1);
  return ValidDeviceChannel(name) ? std::string(name) : std::string{};
}

std::optional<Bytes> FindFormat(Bytes types, const Format &wanted) {
  constexpr std::size_t kMediaTypeSize = 26;
  if (types.size() % kMediaTypeSize) return {};
  std::optional<Bytes> best;
  double best_rate = 0;
  for (std::size_t pos = 0; pos < types.size(); pos += kMediaTypeSize) {
    const auto type = types.subspan(pos, kMediaTypeSize);
    const auto numerator = ReadLE32(type.data() + 9);
    const auto denominator = ReadLE32(type.data() + 13);
    if (type[0] != CAM_MEDIA_FORMAT_H264 || !numerator || !denominator ||
        ReadLE32(type.data() + 1) != wanted.width ||
        ReadLE32(type.data() + 5) != wanted.height) continue;
    const double rate = static_cast<double>(numerator) / denominator;
    if (rate <= wanted.fps && rate > best_rate) {
      best_rate = rate;
      best = type;
    }
  }
  return best;
}

} // namespace

struct CameraBridge::Impl {
  enum class Phase { Idle, Opening, Activating, Listing, Formats, Acquiring, Starting, Streaming };
  HANDLE manager;
  const std::string path, hello;
  int socket = -1;
  std::vector<BYTE> output;
  std::size_t sent = 0;
  bool replying = false;
  std::array<BYTE, 16> state{};
  std::size_t received = 0;
  Clock::time_point status_due{}, retry_at{}, phase_deadline{}, sample_due{};
  Format target{}, requested{};
  bool enabled = false, streaming = false, owned = false, busy = false, release = false;
  std::size_t limit = 0;
  Channel control, device;
  bool control_attempted = false;
  std::vector<std::string> candidates;
  std::size_t next_device = 0;
  std::string current_device;
  BYTE version = 0, stream_index = 0;
  Phase phase = Phase::Idle;
  bool sample_pending = false, keyframe_needed = true;
  std::uint64_t sequence = 0;
  std::vector<BYTE> start, sps, pps, message;

  Impl(HANDLE channels, std::string socket_path, const Identity &identity,
       const char *address, const std::string &username)
      : manager(channels), path(std::move(socket_path)), hello([&] {
          json_object *request = json_object_new_object();
          json_object_object_add(request, "version", json_object_new_int(1));
          json_object_object_add(request, "extension_id", json_object_new_string(identity.extension_id.c_str()));
          json_object_object_add(request, "video", json_object_new_string("camera"));
          json_object_object_add(request, "client_ip", json_object_new_string(address ? address : ""));
          json_object_object_add(request, "client_user", json_object_new_string(username.c_str()));
          std::string line = json_object_to_json_string_ext(request, JSON_C_TO_STRING_PLAIN);
          json_object_put(request);
          return line + '\n';
        }()) {}

  ~Impl() {
    StopDevice();
    if (socket >= 0) close(socket);
  }

  bool Waiting() const { return replying || !output.empty(); }

  void Queue(BYTE command) {
    output = {command};
    sent = 0;
  }

  void StopDevice() {
    if (device.handle && device.Ready()) {
      if (phase == Phase::Streaming || phase == Phase::Starting)
        (void)device.Send(version, CAM_MSG_ID_StopStreamsRequest);
      if (phase != Phase::Opening)
        (void)device.Send(version, CAM_MSG_ID_DeactivateDeviceRequest);
    }
    device.Close();
    phase = Phase::Idle;
    sample_pending = false;
    sps.clear();
    pps.clear();
    keyframe_needed = true;
    if (owned) release = true;
  }

  void DisconnectCore(Clock::time_point now) {
    close(socket);
    socket = -1;
    output.clear();
    replying = false;
    received = 0;
    enabled = streaming = owned = busy = release = false;
    next_device = 0;
    StopDevice();
    retry_at = now + 2s;
  }

  void PollCore(Clock::time_point now) {
    if (socket < 0) {
      if (now < retry_at) return;
      retry_at = now + 2s;
      sockaddr_un address{};
      if (path.size() >= sizeof(address.sun_path)) return;
      address.sun_family = AF_UNIX;
      std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
      socket = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
      if (socket < 0) return;
      if (connect(socket, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) < 0) {
        DisconnectCore(now);
        return;
      }
      output.assign(hello.begin(), hello.end());
      sent = 0;
      sequence = 0;
    }

    if (!Waiting() && (release || now >= status_due)) {
      Queue(release ? 3 : 0);
      release = false;
    }
    if (!output.empty()) {
      const auto count = send(socket, output.data() + sent, output.size() - sent, MSG_NOSIGNAL);
      if (count <= 0) {
        if (count == 0 || (errno != EAGAIN && errno != EINTR)) DisconnectCore(now);
        return;
      }
      sent += static_cast<std::size_t>(count);
      if (sent < output.size()) return;
      output.clear();
      replying = true;
      status_due = now + 250ms;
    }
    if (!replying) return;
    const auto count = recv(socket, state.data() + received, state.size() - received, 0);
    if (count <= 0) {
      if (count == 0 || (errno != EAGAIN && errno != EINTR) || now > status_due + 2s)
        DisconnectCore(now);
      return;
    }
    received += static_cast<std::size_t>(count);
    if (received < state.size()) return;
    received = 0;
    replying = false;
    if (std::memcmp(state.data(), "OKCS", 4) != 0) {
      DisconnectCore(now);
      return;
    }
    const Bytes response(state);
    const Format format{
        static_cast<std::uint16_t>(ReadBE(response.subspan(6, 2))),
        static_cast<std::uint16_t>(ReadBE(response.subspan(8, 2))),
        static_cast<std::uint16_t>(ReadBE(response.subspan(10, 2)))};
    enabled = (state[4] & 1) != 0;
    streaming = enabled && (state[4] & 2) && format.width && format.height && format.fps;
    owned = (state[4] & 4) != 0;
    busy = (state[4] & 8) != 0;
    limit = std::min(kMaxFrame, static_cast<std::size_t>(ReadBE(response.subspan(12, 4))));
    if (!streaming || target != format || busy) {
      StopDevice();
      next_device = 0;
    }
    target = format;
  }

  void PollControl(Clock::time_point now) {
    if (!enabled) return;
    if (!control_attempted) {
      control_attempted = true;
      control.Open(manager, RDPECAM_CONTROL_DVC_CHANNEL_NAME);
    }
    if (!control.handle) return;
    if (!control.Ready()) {
      if (now > control.deadline) control.Close();
      return;
    }
    if (!control.Read(message, kMaxControl)) {
      control.Close();
      StopDevice();
      candidates.clear();
      return;
    }
    if (message.size() < 2) return;
    const BYTE id = message[1];
    if (id == CAM_MSG_ID_SelectVersionRequest && message[0]) {
      version = std::min(kProtocolVersion, message[0]);
      if (!control.Send(version, CAM_MSG_ID_SelectVersionResponse)) {
        control.Close();
      } else {
        std::cerr << "RDP camera channel negotiated version " << unsigned(version) << '\n';
      }
      return;
    }
    if (!version || message[0] != version) return;
    const Bytes payload = Bytes(message).subspan(2);
    if (id == CAM_MSG_ID_DeviceAddedNotification && candidates.size() < 16) {
      auto name = DeviceChannel(payload, true);
      if (!name.empty() && std::find(candidates.begin(), candidates.end(), name) == candidates.end())
        candidates.push_back(std::move(name));
    } else if (id == CAM_MSG_ID_DeviceRemovedNotification) {
      const auto name = DeviceChannel(payload, false);
      if (name == current_device) StopDevice();
      auto position = std::find(candidates.begin(), candidates.end(), name);
      if (position != candidates.end()) {
        if (static_cast<std::size_t>(position - candidates.begin()) < next_device)
          --next_device;
        candidates.erase(position);
      }
    }
  }

  void Advance(Phase next, BYTE command, Bytes payload = {}) {
    if (!device.Send(version, command, payload)) {
      StopDevice();
      return;
    }
    phase = next;
    phase_deadline = Clock::now() + 5s;
  }

  void OfferSample(Bytes input) {
    if (!owned || Waiting() || input.empty() || input.size() > limit) {
      keyframe_needed = true;
      return;
    }
    // MS-RDPECAM carries an H.264 sample. Keep Annex B units and also accept
    // Media Foundation buffers with four-byte NAL lengths.
    auto nals = SplitAnnexB(input.data(), input.size());
    const bool annex_b = input.size() >= 3 && input[0] == 0 && input[1] == 0 &&
        (input[2] == 1 || (input.size() >= 4 && input[2] == 0 && input[3] == 1));
    if (!annex_b) {
      nals.clear();
      std::size_t offset = 0;
      while (input.size() - offset >= 4) {
        const auto length = ReadBE(input.subspan(offset, 4));
        offset += 4;
        if (!length || length > input.size() - offset) return;
        nals.push_back({offset, length});
        offset += length;
      }
      if (offset != input.size()) return;
    }

    bool has_sps = false, has_pps = false;
    std::optional<bool> idr;
    std::size_t length = 0;
    for (const auto &nal : nals) {
      const auto data = input.subspan(nal.offset, nal.size);
      const auto type = data[0] & 0x1f;
      if (type == 7 && nal.size <= 4096) {
        sps.assign(data.begin(), data.end());
        has_sps = true;
      }
      if (type == 8 && nal.size <= 4096) {
        pps.assign(data.begin(), data.end());
        has_pps = true;
      }
      if (type >= 1 && type <= 5 && !idr) idr = (type == 5);
      length += nal.size + 4;
    }
    if (!idr || (keyframe_needed && !*idr)) return;
    if (*idr) {
      if (sps.empty() || pps.empty()) return;
      if (!has_sps) length += sps.size() + 4;
      if (!has_pps) length += pps.size() + 4;
    }
    if (length > limit) {
      keyframe_needed = true;
      return;
    }

    Queue(1);
    const std::array<BYTE, 8> header{'O','K','C','F',1,1,0,0};
    output.insert(output.end(), header.begin(), header.end());
    AppendBE(output, ++sequence, 8);
    AppendBE(output, requested.width, 2);
    AppendBE(output, requested.height, 2);
    AppendBE(output, length, 4);
    auto append_nal = [this](Bytes nal) {
      output.insert(output.end(), {0, 0, 0, 1});
      output.insert(output.end(), nal.begin(), nal.end());
    };
    if (*idr && !has_sps) append_nal(sps);
    if (*idr && !has_pps) append_nal(pps);
    for (const auto &nal : nals) append_nal(input.subspan(nal.offset, nal.size));
    keyframe_needed = false;
  }

  void HandleDeviceMessage(Clock::time_point now) {
    if (message.size() < 2 || message[0] != version) return;
    const BYTE id = message[1];
    const auto body = Bytes(message).subspan(2);
    if (id == CAM_MSG_ID_ErrorResponse) {
      StopDevice();
    } else if (phase == Phase::Activating && id == CAM_MSG_ID_SuccessResponse) {
      Advance(Phase::Listing, CAM_MSG_ID_StreamListRequest);
    } else if (phase == Phase::Listing && id == CAM_MSG_ID_StreamListResponse) {
      for (std::size_t pos = 0; pos + 5 <= body.size() && pos / 5 < 255; pos += 5) {
        if ((body[pos] & CAM_STREAM_FRAME_SOURCE_TYPE_Color) &&
            body[pos + 2] == CAM_STREAM_CATEGORY_Capture) {
          stream_index = static_cast<BYTE>(pos / 5);
          Advance(Phase::Formats, CAM_MSG_ID_MediaTypeListRequest, Bytes(&stream_index, 1));
          return;
        }
      }
      StopDevice();
    } else if (phase == Phase::Formats && id == CAM_MSG_ID_MediaTypeListResponse) {
      const auto type = FindFormat(body, requested);
      if (!type) {
        std::cerr << "RDP camera has no H.264 mode for " << requested.width << 'x'
                  << requested.height << " at up to " << requested.fps << " fps\n";
        StopDevice();
        return;
      }
      start = {stream_index};
      start.insert(start.end(), type->begin(), type->end());
      phase = Phase::Acquiring;
      phase_deadline = now + 5s;
    } else if (phase == Phase::Starting && id == CAM_MSG_ID_SuccessResponse) {
      phase = Phase::Streaming;
      sample_due = now;
      std::cerr << "RDP client camera streaming H.264 " << requested.width << 'x'
                << requested.height << '\n';
    } else if (phase == Phase::Streaming && sample_pending && !body.empty() &&
               body[0] == stream_index &&
               (id == CAM_MSG_ID_SampleResponse || id == CAM_MSG_ID_SampleErrorResponse)) {
      sample_pending = false;
      if (id == CAM_MSG_ID_SampleResponse) OfferSample(body.subspan(1));
      else sample_due = now + 100ms;
    }
  }

  void PollDevice(Clock::time_point now) {
    if (!streaming || busy || !version || release) return;
    if (!device.handle) {
      if (next_device >= candidates.size()) return;
      current_device = candidates[next_device++];
      requested = target;
      device.Open(manager, current_device);
      phase = Phase::Opening;
      phase_deadline = now + 5s;
      return;
    }
    if (((phase != Phase::Streaming || sample_pending) && now > phase_deadline) ||
        !limit) {
      StopDevice();
      return;
    }
    if (phase == Phase::Opening) {
      if (device.Ready()) Advance(Phase::Activating, CAM_MSG_ID_ActivateDeviceRequest);
      return;
    }
    if (!device.Read(message, kMaxFrame + 3)) {
      StopDevice();
      return;
    }
    if (!message.empty()) HandleDeviceMessage(now);
    if (phase == Phase::Acquiring && !Waiting()) {
      if (owned) Advance(Phase::Starting, CAM_MSG_ID_StartStreamsRequest, start);
      else Queue(2);
    } else if (phase == Phase::Streaming && owned && !sample_pending &&
               !Waiting() && now >= sample_due) {
      if (!device.Send(version, CAM_MSG_ID_SampleRequest, Bytes(&stream_index, 1))) {
        StopDevice();
        return;
      }
      sample_pending = true;
      phase_deadline = now + 5s;
      sample_due = now + std::chrono::microseconds(1000000 / requested.fps);
    }
  }

  void Poll() {
    const auto now = Clock::now();
    PollCore(now);
    PollControl(now);
    PollDevice(now);
  }
};

CameraBridge::CameraBridge(HANDLE channels, const std::string &media_socket, const Identity &identity,
                           const char *client_address, const std::string &username)
    : impl_(std::make_unique<Impl>(channels, media_socket, identity, client_address, username)) {}

CameraBridge::~CameraBridge() = default;

void CameraBridge::Poll() { impl_->Poll(); }

unsigned CameraBridge::EventHandles(HANDLE *events) const {
  unsigned count = 0;
  if (auto event = impl_->control.Event()) events[count++] = event;
  if (auto event = impl_->device.Event()) events[count++] = event;
  return count;
}

DWORD CameraBridge::WaitMilliseconds() const {
  return impl_->streaming || impl_->Waiting() ? 10 : 200;
}

} // namespace onekvm::rdp
