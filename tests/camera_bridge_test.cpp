#include "camera.hpp"

#include <freerdp/channels/rdpecam.h>
#include <winpr/error.h>
#include <winpr/wtsapi.h>

#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;

namespace {

struct TestChannel {
  std::deque<std::vector<BYTE>> messages;
};
TestChannel control, camera;
unsigned stops = 0;
constexpr std::array<BYTE, 26> kFormat{
    CAM_MEDIA_FORMAT_H264, 0x00, 0x05, 0, 0, 0xd0, 0x02, 0, 0,
    30, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1};
constexpr std::array<BYTE, 18> kSample{
    0, 0, 0, 2, 0x67, 0x42, 0, 0, 0, 2, 0x68, 0x01, 0, 0, 0, 2, 0x65, 0x88};

void Reply(TestChannel &channel, BYTE type, std::initializer_list<BYTE> payload = {}) {
  std::vector<BYTE> message{2, type};
  message.insert(message.end(), payload);
  channel.messages.push_back(std::move(message));
}

void Transfer(int fd, void *data, std::size_t length, bool writing = false) {
  auto *ptr = static_cast<char *>(data);
  while (length) {
    const auto count = writing ? send(fd, ptr, length, MSG_NOSIGNAL) : recv(fd, ptr, length, 0);
    assert(count > 0);
    ptr += count;
    length -= static_cast<std::size_t>(count);
  }
}

} // namespace

extern "C" {

BOOL WINAPI WTSQuerySessionInformationA(HANDLE, DWORD, WTS_INFO_CLASS field, LPSTR *data,
                                       DWORD *size) {
  assert(field == WTSSessionId);
  *size = sizeof(DWORD);
  *data = static_cast<LPSTR>(std::calloc(1, *size));
  return *data != nullptr;
}

HANDLE WINAPI WTSVirtualChannelOpenEx(DWORD, LPSTR name, DWORD flags) {
  assert(flags == WTS_CHANNEL_OPTION_DYNAMIC);
  if (std::strcmp(name, RDPECAM_CONTROL_DVC_CHANNEL_NAME) == 0) {
    Reply(control, CAM_MSG_ID_SelectVersionRequest);
    return &control;
  }
  assert(std::strcmp(name, "test-camera") == 0);
  return &camera;
}

BOOL WINAPI WTSVirtualChannelClose(HANDLE handle) {
  static_cast<TestChannel *>(handle)->messages.clear();
  return TRUE;
}

BOOL WINAPI WTSVirtualChannelQuery(HANDLE, WTS_VIRTUAL_CLASS field, PVOID *data, DWORD *size) {
  assert(field == WTSVirtualChannelReady);
  auto *ready = static_cast<BOOL *>(std::malloc(sizeof(BOOL)));
  assert(ready);
  *ready = TRUE;
  *data = ready;
  *size = sizeof(BOOL);
  return TRUE;
}

BOOL WINAPI WTSVirtualChannelRead(HANDLE handle, ULONG, PCHAR buffer, ULONG size, PULONG read) {
  auto &messages = static_cast<TestChannel *>(handle)->messages;
  if (messages.empty()) {
    SetLastError(ERROR_NO_DATA);
    *read = 0;
    return FALSE;
  }
  auto &message = messages.front();
  *read = static_cast<ULONG>(message.size());
  if (buffer) {
    assert(size == *read);
    std::memcpy(buffer, message.data(), size);
    messages.pop_front();
  }
  return TRUE;
}

BOOL WINAPI WTSVirtualChannelWrite(HANDLE handle, PCHAR buffer, ULONG length, PULONG written) {
  auto &channel = *static_cast<TestChannel *>(handle);
  assert(length >= 2 && buffer[0] == 2);
  switch (buffer[1]) {
    case CAM_MSG_ID_SelectVersionResponse:
      assert(handle == &control && length == 2);
      Reply(channel, CAM_MSG_ID_DeviceAddedNotification,
            {'T', 0, 0, 0, 't', 'e', 's', 't', '-', 'c', 'a', 'm', 'e', 'r', 'a', 0});
      break;
    case CAM_MSG_ID_ActivateDeviceRequest:
      Reply(channel, CAM_MSG_ID_SuccessResponse);
      break;
    case CAM_MSG_ID_StreamListRequest:
      Reply(channel, CAM_MSG_ID_StreamListResponse, {1, 0, 1, 1, 0});
      break;
    case CAM_MSG_ID_MediaTypeListRequest:
      assert(length == 3 && buffer[2] == 0);
      Reply(channel, CAM_MSG_ID_MediaTypeListResponse);
      channel.messages.back().insert(channel.messages.back().end(), kFormat.begin(), kFormat.end());
      break;
    case CAM_MSG_ID_StartStreamsRequest:
      assert(length == 29 && buffer[2] == 0);
      assert(std::memcmp(buffer + 3, kFormat.data(), kFormat.size()) == 0);
      Reply(channel, CAM_MSG_ID_SuccessResponse);
      break;
    case CAM_MSG_ID_SampleRequest:
      assert(length == 3 && buffer[2] == 0);
      Reply(channel, CAM_MSG_ID_SampleResponse, {0});
      channel.messages.back().insert(channel.messages.back().end(), kSample.begin(), kSample.end());
      break;
    case CAM_MSG_ID_StopStreamsRequest:
      ++stops;
      break;
    case CAM_MSG_ID_DeactivateDeviceRequest:
      break;
    default:
      assert(false);
  }
  *written = length;
  return TRUE;
}

} // extern "C"

int main() {
  char directory[] = "/tmp/onekvm-rdp-camera.XXXXXX";
  assert(mkdtemp(directory));
  const auto path = std::string(directory) + "/media";
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
  const int server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  assert(server >= 0 && bind(server, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
  assert(listen(server, 1) == 0);

  std::atomic<unsigned> accepted = 0;
  std::thread core([&] {
    const int fd = accept(server, nullptr, nullptr);
    assert(fd >= 0);
    timeval timeout{5, 0};
    assert(setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
    std::string hello;
    for (char ch = 0; ch != '\n';) {
      Transfer(fd, &ch, 1);
      hello += ch;
    }
    assert(hello.find("\"video\":\"camera\"") != std::string::npos);
    std::array<BYTE, 16> status{'O','K','C','S',3,0,5,0,2,208,0,30,0,7,8,0};
    Transfer(fd, status.data(), status.size(), true);
    while (true) {
      BYTE command = 0;
      if (recv(fd, &command, 1, 0) == 0) break;
      if (command == 2) status[4] = 7;
      if (command == 1) {
        assert(status[4] == 7);
        std::array<BYTE, 24> header{};
        Transfer(fd, header.data(), header.size());
        assert(std::memcmp(header.data(), "OKCF\x01\x01\0\0", 8) == 0);
        assert(header[16] == 5 && header[18] == 2 && header[19] == 208 && header[23] == 18);
        std::array<BYTE, 18> unit{};
        Transfer(fd, unit.data(), unit.size());
        auto expected = kSample;
        expected[3] = expected[9] = expected[15] = 1;
        assert(unit == expected);
        ++accepted;
        status[4] = 1; // The USB host stops reading, releasing the source.
      }
      Transfer(fd, status.data(), status.size(), true);
    }
    close(fd);
  });

  {
    onekvm::rdp::CameraBridge bridge(nullptr, path, {"rdp", ""}, "localhost", "tester");
    const auto end = std::chrono::steady_clock::now() + 4s;
    while ((accepted == 0 || stops == 0) && std::chrono::steady_clock::now() < end) {
      bridge.Poll();
      std::this_thread::sleep_for(2ms);
    }
    assert(accepted == 1 && stops == 1);
  }
  core.join();
  close(server);
  unlink(path.c_str());
  rmdir(directory);
}
