#pragma once
#include <string_view>
#include <winpr/sspi.h>

namespace onekvm::rdp {
SECURITY_STATUS NtlmPasswordHash(std::string_view username, std::string_view password,
                               const SEC_WINNT_AUTH_IDENTITY *identity, BYTE *hash);
}
