#pragma once
#include "config.hpp"
#include <csignal>
namespace onekvm::rdp {
bool RunServer(const Config &config, const Identity &identity,
               const std::string &data_dir, int listener_fd,
               const volatile std::sig_atomic_t &stop, std::string &error);
bool CheckHealth(const Config &config);
}
