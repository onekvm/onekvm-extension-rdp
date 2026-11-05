#pragma once
#include <cstdint>
#include <set>
#include <vector>
namespace onekvm::rdp {
class Keyboard {
  std::set<std::uint8_t> pressed_;
public:
  bool Update(std::uint16_t flags, std::uint16_t scan);
  void Clear() { pressed_.clear(); }
  std::uint8_t Modifiers() const;
  std::vector<std::uint8_t> Keys() const;
};
std::uint16_t AbsoluteCoordinate(std::uint16_t position, std::uint16_t size);
}
