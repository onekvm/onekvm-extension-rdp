#pragma once
#include <string>
namespace onekvm::rdp {
bool EnsureCertificate(const std::string &directory, std::string &error);
}
