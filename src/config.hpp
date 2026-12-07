#pragma once
#include "protocol_ipc.hpp"
#include <string>
namespace onekvm::rdp {
struct Config {
  bool service_enabled = true;
  std::string listen_address = "127.0.0.1";
  int port = 3389;
  std::string username = "onekvm";
  std::string password;
  bool audio_enabled = true;
  bool camera_enabled = false;
  VideoProfile video{.fps = 0};
  std::string media_socket = "/run/onekvm/extension-media.sock";
  std::string admin_socket = "/run/onekvm/extension-control.sock";
};
std::string DefaultConfigPath();
bool LoadConfig(const std::string &path, Config &config, std::string &error);
bool ValidateConfig(const Config &config, std::string &error);
}
