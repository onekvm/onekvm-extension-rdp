#pragma once

#include <freerdp/types.h>
#include <winpr/wtypes.h>

#include <memory>
#include <string>

#include "protocol_ipc.hpp"

namespace onekvm::rdp {

class CameraBridge {
public:
  CameraBridge(HANDLE channels, const std::string &media_socket, const Identity &identity,
               const char *client_address, const std::string &username);
  ~CameraBridge();

  void Poll();
  unsigned EventHandles(HANDLE *events) const;
  DWORD WaitMilliseconds() const;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace onekvm::rdp
