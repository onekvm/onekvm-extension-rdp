#include "input.hpp"
#include <freerdp/input.h>
#include <algorithm>
#include <array>
namespace onekvm::rdp {
// IBM set-1 scancodes -> USB HID usage. E0 keys are handled separately.
static constexpr std::array<std::uint8_t, 89> usages = {
  0,41,30,31,32,33,34,35,36,37,38,39,45,46,42,43,
  20,26,8,21,23,28,24,12,18,19,47,48,40,224,4,22,
  7,9,10,11,13,14,15,51,52,53,225,49,29,27,6,25,
  5,17,16,54,55,56,229,85,226,44,57,58,59,60,61,62,
  63,64,65,66,67,83,71,95,96,97,86,92,93,94,87,89,
  90,91,98,99,0,0,100,68,69
};
bool Keyboard::Update(std::uint16_t flags, std::uint16_t scan) {
  std::uint8_t key = 0;
  if (flags & KBD_FLAGS_EXTENDED1) key = scan == 0x1d ? 72 : 0;
  else if (flags & KBD_FLAGS_EXTENDED) {
    switch (scan) {
    case 0x1c:key=88;break; case 0x1d:key=228;break; case 0x35:key=84;break;
    case 0x37:key=70;break; case 0x38:key=230;break; case 0x47:key=74;break;
    case 0x48:key=82;break; case 0x49:key=75;break; case 0x4b:key=80;break;
    case 0x4d:key=79;break; case 0x4f:key=77;break; case 0x50:key=81;break;
    case 0x51:key=78;break; case 0x52:key=73;break; case 0x53:key=76;break;
    case 0x5b:key=227;break; case 0x5c:key=231;break; case 0x5d:key=101;break;
    default:break;
    }
  } else if (scan < usages.size()) key = usages[scan];
  if (!key) return false;
  if (flags & KBD_FLAGS_RELEASE) return pressed_.erase(key) != 0;
  return pressed_.insert(key).second;
}
std::uint8_t Keyboard::Modifiers() const {
  std::uint8_t result = 0;
  for (auto key : pressed_) if (key >= 224 && key <= 231) result |= 1u << (key-224);
  return result;
}
std::vector<std::uint8_t> Keyboard::Keys() const {
  std::vector<std::uint8_t> keys;
  for (auto key : pressed_) if (key < 224) keys.push_back(key);
  if (keys.size() > 6) return std::vector<std::uint8_t>(6, 1); // HID rollover
  return keys;
}
std::uint16_t AbsoluteCoordinate(std::uint16_t p, std::uint16_t size) {
  return size <= 1 ? 0 : static_cast<std::uint16_t>(
    static_cast<std::uint32_t>(std::min<std::uint16_t>(p,size-1))*32767/(size-1));
}
}
