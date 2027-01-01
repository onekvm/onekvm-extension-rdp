#include "tls.hpp"
#include "userdata.hpp"
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/rsa.h>
#include <filesystem>
#include <sys/stat.h>
namespace onekvm::rdp {
bool EnsureCertificate(const std::string &directory, std::string &error) {
  const auto key_path = directory + "/server.key", cert_path = directory + "/server.crt";
  if (std::filesystem::exists(key_path) && std::filesystem::exists(cert_path)) return true;
  EVP_PKEY *key = EVP_RSA_gen(2048);
  X509 *cert = X509_new();
  bool ok = key && cert;
  if (ok) {
    auto *name = X509_get_subject_name(cert);
    ok = X509_set_version(cert, 2) && ASN1_INTEGER_set(X509_get_serialNumber(cert), 1) &&
      X509_gmtime_adj(X509_getm_notBefore(cert), -3600) &&
      X509_gmtime_adj(X509_getm_notAfter(cert), 315360000L) && X509_set_pubkey(cert, key) &&
      X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC,
        reinterpret_cast<const unsigned char *>("OneKVM RDP"), -1,-1,0) &&
      X509_set_issuer_name(cert,name) && X509_sign(cert,key,EVP_sha256());
  }
  // Key generation can take longer than the short write window.
  UserdataWrite lease;
  if (ok && !lease.begin(error)) {
    EVP_PKEY_free(key);
    X509_free(cert);
    return false;
  }
  if (ok && !std::getenv("ONEKVM_EXTENSION_SOCKET")) {
    std::error_code ec;
    std::filesystem::create_directories(directory, ec);
    ok = !ec && chmod(directory.c_str(), 0700) == 0;
  }
  // A restrictive umask also protects the temporary private key.
  auto old_mask = umask(0077);
  FILE *kf = ok ? fopen((key_path+".tmp").c_str(),"w") : nullptr;
  FILE *cf = ok ? fopen((cert_path+".tmp").c_str(),"w") : nullptr;
  ok = ok && kf && cf && PEM_write_PrivateKey(kf,key,nullptr,nullptr,0,nullptr,nullptr) &&
       PEM_write_X509(cf,cert);
  if (kf && fclose(kf)) ok = false;
  if (cf && fclose(cf)) ok = false;
  umask(old_mask);
  if (ok) ok = rename((key_path+".tmp").c_str(),key_path.c_str()) == 0 &&
               rename((cert_path+".tmp").c_str(),cert_path.c_str()) == 0;
  EVP_PKEY_free(key); X509_free(cert);
  if (!ok) {
    error = "cannot create RDP TLS certificate";
    return false;
  }
  return lease.finish(error);
}
}
