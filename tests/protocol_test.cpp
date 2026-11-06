#include "config.hpp"
#include "input.hpp"
#include "auth.hpp"
#include "frame_window.hpp"
#include <freerdp/input.h>
#include <array>
#include <cstring>
#include <cassert>
#include <fstream>
#include <filesystem>
#include <unistd.h>
using namespace onekvm::rdp;
int main() {
  FrameWindow window;
  for (unsigned frame=1;frame<=8;++frame) {
    assert(window.CanSend());window.Sent(frame);
  }
  assert(!window.CanSend());
  window.Acknowledge(4,false);assert(window.CanSend() && window.InFlight()==4);
  window.Acknowledge(2,false);assert(window.InFlight()==4);
  window.Acknowledge(99,false);assert(window.InFlight()==4);
  window.Acknowledge(8,true);window.Sent(100);assert(window.CanSend());
  window.Acknowledge(100,false);window.Sent(108);assert(!window.CanSend());
  window.SetLimit(32);assert(window.CanSend());
  window.Sent(132);assert(!window.CanSend());
  window.Acknowledge(132,false);assert(window.CanSend());
  FrameWindow wrap(0xfffffffcU);
  wrap.Sent(4);assert(!wrap.CanSend() && wrap.InFlight()==8);
  wrap.Acknowledge(0,false);assert(wrap.CanSend() && wrap.InFlight()==4);
  wrap.Acknowledge(0xffffffffU,false);assert(wrap.InFlight()==4);
  WCHAR user[]={'U','s','e','r'};
  WCHAR domain[]={'D','o','m','a','i','n'};
  SEC_WINNT_AUTH_IDENTITY identity{};
  identity.Flags=SEC_WINNT_AUTH_IDENTITY_UNICODE;
  identity.User=user;identity.UserLength=4;
  identity.Domain=domain;identity.DomainLength=6;
  std::array<BYTE,16> hash{};
  const std::array<BYTE,16> expected={0x0c,0x86,0x8a,0x40,0x3b,0xfd,0x7a,0x93,
                                     0xa3,0x00,0x1e,0xf2,0x2e,0xf0,0x2e,0x3f};
  assert(NtlmPasswordHash("User","Password",&identity,hash.data())==SEC_E_OK);
  assert(hash==expected);
  assert(NtlmPasswordHash("Other","Password",&identity,hash.data())==SEC_E_LOGON_DENIED);
  assert(NtlmPasswordHash("User","",&identity,hash.data())==SEC_E_LOGON_DENIED);
  assert(NtlmPasswordHash("User","Password",nullptr,hash.data())==SEC_E_INVALID_TOKEN);
  identity.Flags=SEC_WINNT_AUTH_IDENTITY_ANSI;
  assert(NtlmPasswordHash("User","Password",&identity,hash.data())==SEC_E_INVALID_TOKEN);
  Keyboard k;
  assert(k.Update(0,0x1e));assert(!k.Update(0,0x1e));assert(k.Keys()==std::vector<std::uint8_t>{4});
  assert(k.Update(0,0x2a));assert(k.Modifiers()==2);
  assert(k.Update(KBD_FLAGS_EXTENDED,0x1d));assert(k.Modifiers()==18);
  assert(k.Update(KBD_FLAGS_RELEASE,0x1e));assert(k.Keys().empty());
  assert(k.Update(KBD_FLAGS_EXTENDED,0x48));assert(k.Keys()==std::vector<std::uint8_t>{82});
  assert(k.Update(KBD_FLAGS_EXTENDED|KBD_FLAGS_RELEASE,0x48));
  k.Clear();assert(k.Modifiers()==0);assert(k.Keys().empty());
  assert(!k.Update(0,255));
  assert(AbsoluteCoordinate(1919,1920)==32767);assert(AbsoluteCoordinate(65535,1920)==32767);
  assert(AbsoluteCoordinate(10,1)==0);assert(AbsoluteCoordinate(0,1920)==0);
  Config c;std::string error;assert(ValidateConfig(c,error));
  c.video.min_qp=40;c.video.max_qp=30;assert(!ValidateConfig(c,error));
  c=Config{};c.video.bitrate_kbps=3000;c.video.initial_qp=20;assert(!ValidateConfig(c,error));
  auto path=std::filesystem::temp_directory_path()/("onekvm-rdp-test-"+std::to_string(getpid())+".json");
  auto parse=[&](const std::string &json) {
    {std::ofstream out(path);out << json;}
    c=Config{};return LoadConfig(path,c,error);
  };
  assert(parse("{\"port\":3390,\"codec\":\"h264\",\"audio_enabled\":false}"));
  assert(c.port==3390 && !c.audio_enabled);
  assert(!parse("{\"codec\":\"h265\"}"));
  assert(!parse("{\"port\":999999999999}"));
  assert(!parse("{\"port\":true}"));assert(!parse("{} []"));
  assert(!parse("{\"unknown\":1}"));assert(!parse("{\"quality_factor\":0}"));
  assert(!parse("{\"password\":\"x\\u0000y\"}"));
  std::filesystem::remove(path);
}
