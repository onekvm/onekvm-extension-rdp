#include "config.hpp"
#include "server.hpp"
#include "socket_activation.hpp"
#include "tls.hpp"
#include <csignal>
#include <cstdlib>
#include <iostream>
namespace { volatile std::sig_atomic_t stopping=0; void Stop(int){stopping=1;} }
int main(int argc,char **argv) {
  using namespace onekvm::rdp;
  try {
    bool health=false;std::string config_path=DefaultConfigPath();
    for (int i=1;i<argc;++i) {
      std::string arg=argv[i];
      if (arg=="--health") health=true;
      else if (arg=="--config" && i+1<argc) config_path=argv[++i];
      else {std::cerr << "invalid argument\n";return 2;}
    }
    Config config;std::string error;
    if (!LoadConfig(config_path,config,error)) {std::cerr << error << '\n';return 1;}
    if (!config.service_enabled) return 0;
    if (health) return CheckHealth(config) ? 0 : 1;
    if (config.password.empty()) {std::cerr << "Set an RDP password before starting the server\n";return 1;}
    const char *data=std::getenv("ONEKVM_EXTENSION_DATA");
    if (!data || !*data) {std::cerr << "extension data directory is required\n";return 1;}
    if (!EnsureCertificate(data,error)) {std::cerr << error << '\n';return 1;}
    Identity identity;
    if (!LoadIdentity(identity,error)) {std::cerr << error << '\n';return 1;}
    int fd=-1,family=AF_UNSPEC;
    if (!onekvm::activation::TakeListener(fd,family,error)) {std::cerr << error << '\n';return 1;}
    std::signal(SIGTERM,Stop);std::signal(SIGINT,Stop);std::signal(SIGPIPE,SIG_IGN);
    if (!RunServer(config,identity,data,fd,stopping,error)) {std::cerr << error << '\n';return 1;}
    return 0;
  } catch (const std::exception &e) {std::cerr << "RDP service: " << e.what() << '\n';return 1;}
}
