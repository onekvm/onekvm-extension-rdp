#include "auth.hpp"
#include <winpr/ntlm.h>
#include <winpr/string.h>
#include <openssl/crypto.h>
#include <array>
#include <string>

namespace onekvm::rdp {
SECURITY_STATUS NtlmPasswordHash(std::string_view username, std::string_view password,
                               const SEC_WINNT_AUTH_IDENTITY *identity, BYTE *hash) {
  if (!identity || !hash || !identity->User || !identity->UserLength ||
      identity->UserLength > 128 || identity->DomainLength > 256 ||
      (identity->DomainLength && !identity->Domain) ||
      !(identity->Flags & SEC_WINNT_AUTH_IDENTITY_UNICODE)) return SEC_E_INVALID_TOKEN;
  if (username.empty() || password.empty() || password.size() > 256) return SEC_E_LOGON_DENIED;
  const auto size=ConvertWCharNToUtf8(identity->User,identity->UserLength,nullptr,0);
  if (size<=0 || size>512) return SEC_E_INVALID_TOKEN;
  std::string user(static_cast<std::size_t>(size)+1,'\0');
  if (ConvertWCharNToUtf8(identity->User,identity->UserLength,user.data(),user.size())!=size)
    return SEC_E_INVALID_TOKEN;
  user.resize(static_cast<std::size_t>(size));
  if (user!=username) return SEC_E_LOGON_DENIED;
  std::array<BYTE,16> nt{};
  const bool ok=NTOWFv1A(const_cast<char *>(password.data()),
                         static_cast<UINT32>(password.size()),nt.data()) &&
    NTOWFv2FromHashW(nt.data(),identity->User,identity->UserLength*sizeof(WCHAR),
                     identity->Domain,identity->DomainLength*sizeof(WCHAR),hash);
  OPENSSL_cleanse(nt.data(),nt.size());
  return ok ? SEC_E_OK : SEC_E_INTERNAL_ERROR;
}
}
