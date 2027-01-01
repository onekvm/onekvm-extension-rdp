#pragma once

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

namespace onekvm {

// A managed extension must receive both replies, even on writable systems.
class UserdataWrite {
public:
  UserdataWrite() = default;
  UserdataWrite(const UserdataWrite &) = delete;
  UserdataWrite &operator=(const UserdataWrite &) = delete;

  ~UserdataWrite() {
    if (fd_ >= 0)
      close(fd_);
  }

  bool begin(std::string &error) {
    if (!std::getenv("ONEKVM_EXTENSION_SOCKET"))
      return true;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    constexpr char path[] = "/run/onekvm/extension-userdata-write.sock";
    std::memcpy(address.sun_path, path, sizeof(path));
    const timeval timeout{5, 0};
    fd_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd_ < 0 ||
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
        setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) ||
        connect(fd_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) ||
        send(fd_, "W", 1, MSG_NOSIGNAL) != 1) {
      error = std::string("request userdata write: ") + std::strerror(errno);
      return false;
    }
    if (!acknowledged()) {
      error = "userdata write was not granted";
      return false;
    }
    return true;
  }

  bool finish(std::string &error) {
    if (fd_ >= 0 && (shutdown(fd_, SHUT_WR) || !acknowledged())) {
      error = "userdata write completion was not acknowledged";
      return false;
    }
    return true;
  }

private:
  bool acknowledged() const {
    for (char expected : {'o', 'k', '\n'}) {
      char byte;
      ssize_t count;
      do {
        count = read(fd_, &byte, 1);
      } while (count < 0 && errno == EINTR);
      if (count != 1 || byte != expected)
        return false;
    }
    return true;
  }

  int fd_ = -1;
};

} // namespace onekvm
