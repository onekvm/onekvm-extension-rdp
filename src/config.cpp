#include "config.hpp"
#include <json-c/json.h>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
namespace onekvm::rdp {
std::string DefaultConfigPath() {
  const char *root = std::getenv("ONEKVM_EXTENSION_CONFIG");
  return std::string(root ? root : "/run/onekvm/extensions/rdp") + "/config.json";
}
bool ValidateConfig(const Config &c, std::string &error) {
  if (c.port < 1 || c.port > 65535 || c.listen_address.empty() ||
      c.listen_address.size() > 64 || c.username.empty() || c.username.size() > 128 ||
      c.password.size() > 256 || c.video.fps < 1 || c.video.fps > 60 ||
      !std::isfinite(c.video.quality_factor) || c.video.quality_factor < 0.1 ||
      c.video.quality_factor > 1 || c.video.bitrate_kbps < 0 ||
      c.video.bitrate_kbps > 10000 || c.video.gop < 0 || c.video.gop > 600 ||
      c.video.min_qp < 0 || c.video.min_qp > 51 || c.video.max_qp < 0 ||
      c.video.max_qp > 51 || c.video.initial_qp < 0 || c.video.initial_qp > 51 ||
      (c.video.min_qp && c.video.max_qp && c.video.min_qp > c.video.max_qp) ||
      (c.video.bitrate_kbps && (c.video.initial_qp || c.video.min_qp || c.video.max_qp))) {
    error = "invalid RDP endpoint, credentials, or video settings";
    return false;
  }
  return true;
}
bool LoadConfig(const std::string &path, Config &c, std::string &error) {
  std::ifstream input(path, std::ios::binary | std::ios::ate);
  if (!input || input.tellg() < 0 || input.tellg() > (1 << 20)) {
    error = "cannot read RDP configuration";
    return false;
  }
  input.seekg(0);
  std::string data{std::istreambuf_iterator<char>(input), {}};
  auto *tok = json_tokener_new_ex(16);
  if (!tok) return false;
  json_tokener_set_flags(tok, JSON_TOKENER_STRICT);
  auto *root = json_tokener_parse_ex(tok, data.data(), static_cast<int>(data.size()));
  bool valid = json_tokener_get_error(tok) == json_tokener_success && root &&
               json_object_is_type(root, json_type_object);
  auto end = json_tokener_get_parse_end(tok);
  json_tokener_free(tok);
  while (end < data.size() && std::isspace(static_cast<unsigned char>(data[end]))) ++end;
  valid = valid && end == data.size();
  auto boolean = [&](const char *key, bool &target) {
    json_object *v = nullptr;
    if (!json_object_object_get_ex(root, key, &v)) return true;
    if (!json_object_is_type(v, json_type_boolean)) return false;
    target = json_object_get_boolean(v); return true;
  };
  auto string = [&](const char *key, std::string &target) {
    json_object *v = nullptr;
    if (!json_object_object_get_ex(root, key, &v)) return true;
    if (!json_object_is_type(v, json_type_string)) return false;
    target.assign(json_object_get_string(v), json_object_get_string_len(v));
    return target.find('\0') == std::string::npos;
  };
  auto integer = [&](const char *key, int &target) {
    json_object *v = nullptr;
    if (!json_object_object_get_ex(root, key, &v)) return true;
    if (!json_object_is_type(v, json_type_int)) return false;
    auto n = json_object_get_int64(v);
    if (n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max()) return false;
    target = static_cast<int>(n); return true;
  };
  if (valid) {
    static const std::set<std::string> allowed = {"service_enabled", "listen_address", "port",
      "username", "password", "audio_enabled", "codec", "fps", "quality_factor", "bitrate_kbps",
      "initial_qp", "min_qp", "max_qp", "gop"};
    json_object_object_foreach(root, key, value) {
      (void)value; if (!allowed.contains(key)) valid = false;
    }
    std::string codec = "h264";
    valid = valid && boolean("service_enabled", c.service_enabled) &&
      boolean("audio_enabled", c.audio_enabled) && string("listen_address", c.listen_address) &&
      string("username", c.username) && string("password", c.password) && string("codec", codec) &&
      codec == "h264" && integer("port", c.port) && integer("fps", c.video.fps) &&
      integer("bitrate_kbps", c.video.bitrate_kbps) && integer("gop", c.video.gop) &&
      integer("initial_qp", c.video.initial_qp) && integer("min_qp", c.video.min_qp) &&
      integer("max_qp", c.video.max_qp);
    json_object *quality = nullptr;
    if (json_object_object_get_ex(root, "quality_factor", &quality)) {
      valid = valid && (json_object_is_type(quality, json_type_double) ||
                        json_object_is_type(quality, json_type_int));
      c.video.quality_factor = json_object_get_double(quality);
    }
  }
  if (root) json_object_put(root);
  if (!valid) { error = "invalid RDP configuration"; return false; }
  return ValidateConfig(c, error);
}
}
