#include "server.hpp"
#include "auth.hpp"
#include "admin_hid.hpp"
#include "camera.hpp"
#include "input.hpp"
#include "input_dispatch.hpp"
#include "frame_window.hpp"
#include "transport_batch.hpp"
#include <freerdp/peer.h>
#include <freerdp/freerdp.h>
#include <freerdp/channels/channels.h>
#include <freerdp/channels/rdpdr.h>
#include <freerdp/listener.h>
#include <freerdp/settings.h>
#include <freerdp/input.h>
#include <freerdp/update.h>
#include <freerdp/transport_io.h>
#include <freerdp/codec/color.h>
#include <freerdp/crypto/certificate.h>
#include <freerdp/crypto/privatekey.h>
#include <freerdp/server/rdpgfx.h>
#include <freerdp/server/rdpsnd.h>
#include <freerdp/channels/wtsvc.h>
#include <winpr/synch.h>
#include <winpr/sysinfo.h>
#include <winpr/wtsapi.h>
#include <openssl/crypto.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <netdb.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace onekvm::rdp {
namespace {
constexpr std::size_t kMaxVideoBytes = 8U << 20;
constexpr unsigned kAudioRate = 48000;
constexpr unsigned kAudioSampleBytes = 2;
constexpr unsigned kAudioFrameBytes = 2 * kAudioSampleBytes;
constexpr unsigned kMaxAudioPacketFrames = kAudioRate * 120 / 1000;
struct Frame {
  std::vector<BYTE> bytes;
  std::uint16_t width = 0, height = 0;
  bool keyframe = false;
  UINT32 timestamp = 0;
};
struct AudioPacket {
  std::vector<BYTE> bytes;
  std::uint64_t pts_usec;
};
struct Session;
struct Context { rdpContext base; Session *session; };
Session &Get(rdpContext *c) { return *reinterpret_cast<Context *>(c)->session; }

struct Session {
  const Config &config;
  const Identity &identity;
  const std::string &data_dir;
  freerdp_peer *peer;
  HANDLE vcm = nullptr, wake = nullptr;
  RdpgfxServerContext *gfx = nullptr;
  RdpsndServerContext *sound = nullptr;
  std::unique_ptr<AdminHID> hid;
  std::unique_ptr<InputDispatcher> input;
  std::unique_ptr<TransportBatch> transport_batch;
  std::optional<rdpTransportIo> original_io;
  std::unique_ptr<MediaSubscription> media;
  std::unique_ptr<CameraBridge> camera;
  std::unique_ptr<SessionReporter> reporter;
  Keyboard keyboard;
  std::uint16_t buttons = 0, width = 0, height = 0;
  std::uint16_t pointer_x = 0, pointer_y = 0;
  bool pointer_used = false;
  UINT32 frame_id = 0, acknowledged = 0;
  FrameWindow frame_window;
  bool authenticated = false, active = false, opened = false, caps = false, surface = false;
  std::atomic<bool> audio_ready{false};
  bool waiting_keyframe = true;
  bool video_backpressured = false, deferred_keyframe = false;
  std::atomic<bool> failed{false};
  std::mutex mutex;
  std::deque<Frame> frames;
  std::deque<AudioPacket> audio;
  std::size_t queued_bytes = 0;
  AUDIO_FORMAT pcm{WAVE_FORMAT_PCM, 2, kAudioRate, kAudioRate * kAudioFrameBytes,
                   kAudioFrameBytes, 16, 0, nullptr};
  std::optional<std::chrono::steady_clock::time_point> graphics_started;
  const bool diagnostics = std::getenv("ONEKVM_RDP_DIAGNOSTICS") != nullptr;
  const bool legacy_input = std::getenv("ONEKVM_RDP_LEGACY_INPUT") != nullptr;
  const bool legacy_frame_flow = std::getenv("ONEKVM_RDP_LEGACY_FRAME_FLOW") != nullptr;
  const bool legacy_video_queue = std::getenv("ONEKVM_RDP_LEGACY_VIDEO_QUEUE") != nullptr;
  const bool legacy_tls_writes = std::getenv("ONEKVM_RDP_LEGACY_TLS_WRITES") != nullptr;
  const std::size_t max_queued_frames = legacy_video_queue ? 4 : 16;
  std::atomic<std::uint64_t> input_frames{0}, dropped_frames{0}, keyframes{0};
  std::uint64_t peer_us=0, channel_us=0, gfx_us=0, send_us=0;
  std::uint64_t last_input=0,last_dropped=0,last_keys=0;
  UINT32 last_sent=0,last_ack=0;
  std::chrono::steady_clock::time_point last_report=std::chrono::steady_clock::now();

  template<typename Function> auto Measure(std::uint64_t &elapsed,Function function) {
    if (!diagnostics) return function();
    const auto start=std::chrono::steady_clock::now();
    auto result=function();
    elapsed+=std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::steady_clock::now()-start).count();
    return result;
  }
  void Report() {
    if (!diagnostics || !caps) return;
    const auto now=std::chrono::steady_clock::now();
    const auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(now-last_report).count();
    if (elapsed<1000) return;
    const auto incoming=input_frames.load(),dropped=dropped_frames.load(),keys=keyframes.load();
    const auto tick_before=GetTickCount64();
    const auto epoch_us=std::chrono::duration_cast<std::chrono::microseconds>(
      std::chrono::system_clock::now().time_since_epoch()).count();
    const auto tick_after=GetTickCount64();
    std::cerr << "RDP timing tick_ms=" << (tick_before+tick_after)/2 << " epoch_us=" << epoch_us
      << " clock_span_ms=" << tick_after-tick_before
      << " queue_limit=" << max_queued_frames << " single_frame=" << !legacy_video_queue
      << " async_input=" << !legacy_input
      << " tls_batch=" << !legacy_tls_writes
      << " frame_flow=" << !legacy_frame_flow << " in_flight=" << frame_window.InFlight()
      << " ack_suspended=" << frame_window.Suspended()
      << " ms=" << elapsed << " input=" << incoming-last_input
      << " sent=" << frame_id-last_sent << " ack=" << acknowledged-last_ack
      << " dropped=" << dropped-last_dropped << " keyframes=" << keys-last_keys
      << " peer_us=" << peer_us << " channel_us=" << channel_us
      << " gfx_us=" << gfx_us << " send_us=" << send_us << '\n';
    last_input=incoming;last_dropped=dropped;last_keys=keys;
    last_sent=frame_id;last_ack=acknowledged;last_report=now;
    peer_us=channel_us=gfx_us=send_us=0;
  }

  Session(const Config &c, const Identity &i, const std::string &d, freerdp_peer *p)
    : config(c), identity(i), data_dir(d), peer(p) {}
  bool FlushChannels(BOOL auto_open) {
    if (transport_batch) transport_batch->Begin();
    const auto result=WTSVirtualChannelManagerCheckFileDescriptorEx(vcm,auto_open);
    const bool flushed=!transport_batch || transport_batch->End();
    return result && flushed;
  }
  ~Session() {
    if (media) media->Stop();
    camera.reset();
    // Join the HID worker before neutral reports; a late queued press must
    // never arrive after disconnect releases the keyboard and mouse.
    input.reset();
    if (hid && authenticated) {
      std::string ignored;
      (void)hid->SendKeyboard(0,{},ignored);
      if (pointer_used) (void)hid->SendAbsoluteMouse(0,pointer_x,pointer_y,ignored);
      (void)hid->SendMouse(0,0,ignored);
    }
    reporter.reset();
    if (sound) rdpsnd_server_context_free(sound);
    if (gfx) rdpgfx_server_context_free(gfx);
    if (vcm) WTSCloseServer(vcm);
    if (wake) CloseHandle(wake);
    if (original_io) (void)freerdp_set_io_callbacks(peer->context,&*original_io);
    if (authenticated) std::cerr << "RDP session closed: H.264 frames=" << frame_id
                                << ", acknowledged=" << acknowledged << '\n';
  }

  void Video(std::vector<NalPacket> packets) {
    if (packets.empty()) return;
    if (diagnostics) { ++input_frames;if(packets.front().keyframe)++keyframes; }
    {
      std::lock_guard lock(mutex);
      if (deferred_keyframe) {
        if (diagnostics) ++dropped_frames;
        return;
      }
    }
    Frame frame;
    frame.timestamp=static_cast<UINT32>(GetTickCount64());
    frame.width = packets.front().width; frame.height = packets.front().height;
    frame.keyframe = packets.front().keyframe;
    for (const auto &n : packets) {
      if (n.size > kMaxVideoBytes-4 || frame.bytes.size() > kMaxVideoBytes-n.size-4) {
        failed = true; SetEvent(wake); return;
      }
      frame.bytes.insert(frame.bytes.end(),{0,0,0,1});
      frame.bytes.insert(frame.bytes.end(),n.data,n.data+n.size);
    }
    bool request = false;
    {
      std::lock_guard lock(mutex);
      if (frames.size() >= max_queued_frames || queued_bytes+frame.bytes.size() > kMaxVideoBytes) {
        if (diagnostics) dropped_frames+=frames.size();
        frames.clear(); queued_bytes = 0; waiting_keyframe = true;
        deferred_keyframe=video_backpressured;
        request=!deferred_keyframe;
      }
      if (!deferred_keyframe && (!waiting_keyframe || frame.keyframe)) {
        waiting_keyframe = false; queued_bytes += frame.bytes.size();
        frames.push_back(std::move(frame)); SetEvent(wake);
      }
    }
    if (request && media) media->RequestKeyFrame();
  }
  void Audio(NalPacket packet) {
    if (!audio_ready) return;
    const auto channels = packet.height;
    if (packet.width != kAudioRate || (channels != 1 && channels != 2)) return;
    const auto input_frame_bytes = channels * kAudioSampleBytes;
    const auto samples = packet.size / input_frame_bytes;
    if (!samples || samples > kMaxAudioPacketFrames || packet.size % input_frame_bytes) return;

    AudioPacket pcm_packet{{}, packet.pts_usec};
    if (channels == 2) {
      pcm_packet.bytes.assign(packet.data, packet.data + packet.size);
    } else {
      // Keep the negotiated stereo format when Core captures mono.
      pcm_packet.bytes.resize(samples * kAudioFrameBytes);
      for (std::size_t i = 0; i < samples; ++i) {
        const auto *sample = packet.data + i * kAudioSampleBytes;
        auto *frame = pcm_packet.bytes.data() + i * kAudioFrameBytes;
        std::memcpy(frame, sample, kAudioSampleBytes);
        std::memcpy(frame + kAudioSampleBytes, sample, kAudioSampleBytes);
      }
    }
    std::lock_guard lock(mutex);
    if (audio.size() >= 10) audio.pop_front();
    audio.push_back(std::move(pcm_packet));
    SetEvent(wake);
  }
  bool SetupSurface(std::uint16_t w, std::uint16_t h) {
    if (!w || !h) return false;
    if (surface) {
      RDPGFX_DELETE_SURFACE_PDU del{1};
      if (gfx->DeleteSurface(gfx,&del)) return false;
      surface = false;
    }
    MONITOR_DEF monitor{};
    monitor.right = w-1; monitor.bottom = h-1; monitor.flags = 1;
    RDPGFX_RESET_GRAPHICS_PDU reset{};
    reset.width=w;reset.height=h;reset.monitorCount=1;reset.monitorDefArray=&monitor;
    RDPGFX_CREATE_SURFACE_PDU create{1,w,h,GFX_PIXEL_FORMAT_XRGB_8888};
    RDPGFX_MAP_SURFACE_TO_OUTPUT_PDU map{1,0,0,0};
    if (gfx->ResetGraphics(gfx,&reset) || gfx->CreateSurface(gfx,&create) ||
        gfx->MapSurfaceToOutput(gfx,&map)) return false;
    surface = true; width = w; height = h;
    return true;
  }
  bool SendMedia() {
    const bool frame_blocked=!legacy_frame_flow && !frame_window.CanSend();
    if (peer->IsWriteBlocked(peer)) {
      std::lock_guard lock(mutex);
      video_backpressured=!legacy_frame_flow;
      ResetEvent(wake);
      return true;
    }
    bool request_keyframe=false;
    std::deque<Frame> video;
    std::deque<AudioPacket> samples;
    {
      std::lock_guard lock(mutex);
      video_backpressured=frame_blocked;
      if (!frame_blocked) {
        if (deferred_keyframe) {
          deferred_keyframe=false;request_keyframe=true;
        }
        if (legacy_video_queue) {
          video.swap(frames);queued_bytes=0;
        } else if (!frames.empty()) {
          // Flush one compressed frame before returning to input/channel events.
          queued_bytes-=frames.front().bytes.size();
          video.push_back(std::move(frames.front()));frames.pop_front();
        }
      }
      samples.swap(audio);
      if (frame_blocked || frames.empty()) ResetEvent(wake);
      else SetEvent(wake);
    }
    // Defer resynchronization until the peer has room; repeatedly requesting
    // IDRs while its decode queue is full only increases the pending work.
    if (request_keyframe && media) media->RequestKeyFrame();
    for (auto &f : video) {
      if ((!surface || f.width != width || f.height != height) &&
          !SetupSurface(f.width,f.height)) return false;
      RECTANGLE_16 rect{0,0,width,height};
      RDPGFX_H264_QUANT_QUALITY quality{}; quality.qp=22;quality.qualityVal=100;
      RDPGFX_AVC420_BITMAP_STREAM bitstream{};
      bitstream.meta={1,&rect,&quality};
      bitstream.length=static_cast<UINT32>(f.bytes.size()); bitstream.data=f.bytes.data();
      RDPGFX_SURFACE_COMMAND cmd{};
      cmd.surfaceId=1;cmd.codecId=RDPGFX_CODECID_AVC420;cmd.format=PIXEL_FORMAT_BGRX32;
      cmd.right=width;cmd.bottom=height;cmd.width=width;cmd.height=height;cmd.extra=&bitstream;
      RDPGFX_START_FRAME_PDU start{f.timestamp,++frame_id};
      RDPGFX_END_FRAME_PDU end{frame_id};
      if (gfx->SurfaceFrameCommand(gfx,&cmd,&start,&end)) return false;
      frame_window.Sent(frame_id);
    }
    if (sound && audio_ready) {
      for (const auto &packet : samples) {
        const auto timestamp = static_cast<UINT16>(packet.pts_usec / 1000);
        if (sound->SendSamples(sound, packet.bytes.data(),
                               packet.bytes.size() / kAudioFrameBytes, timestamp)) return false;
      }
    }
    return true;
  }
};

bool ConstantEqual(const std::string &expected, const char *actual) {
  return actual && expected.size()==std::strlen(actual) &&
         CRYPTO_memcmp(expected.data(),actual,expected.size())==0;
}
BOOL NewContext(freerdp_peer *peer,rdpContext *ctx) {
  auto &s=*static_cast<Session *>(peer->ContextExtra);
  reinterpret_cast<Context *>(ctx)->session=&s;
  s.wake=CreateEvent(nullptr,TRUE,FALSE,nullptr);
  s.vcm=WTSOpenServerA(reinterpret_cast<LPSTR>(ctx));
  return s.wake && s.vcm && s.vcm!=INVALID_HANDLE_VALUE;
}
BOOL CheckCredentials(freerdp_peer *peer) {
  // Client Info has arrived at PostConnect; TLS negotiation precedes credentials.
  auto &s=Get(peer->context);
  auto *settings=peer->context->settings;
  s.authenticated=ConstantEqual(s.config.username,freerdp_settings_get_string(settings,FreeRDP_Username)) &&
    ConstantEqual(s.config.password,freerdp_settings_get_string(settings,FreeRDP_Password));
  if (!s.authenticated) std::cerr << "RDP authentication rejected\n";
  return s.authenticated;
}
SECURITY_STATUS NtlmHash(void *client,const SEC_WINNT_AUTH_IDENTITY *identity,
                         const SecBuffer *,const BYTE *,const BYTE *,const SecBuffer *,BYTE *hash) {
  auto &s=Get(static_cast<freerdp_peer *>(client)->context);
  return NtlmPasswordHash(s.config.username,s.config.password,identity,hash);
}
BOOL Logon(freerdp_peer *peer,const SEC_WINNT_AUTH_IDENTITY *,BOOL automatic) {
  // NLA credentials are available before Client Info, which may omit its password.
  if (!automatic) return TRUE;
  if (!CheckCredentials(peer)) return FALSE;
  std::cerr << "RDP NLA authentication succeeded\n";
  return TRUE;
}
UINT Caps(RdpgfxServerContext *gfx,const RDPGFX_CAPS_ADVERTISE_PDU *pdu) {
  auto &s=*static_cast<Session *>(gfx->custom);
  const RDPGFX_CAPSET *selected=nullptr;
  for (UINT32 i=0;i<pdu->capsSetCount;++i) {
    auto &c=pdu->capsSets[i];
    bool avc=(c.version==RDPGFX_CAPVERSION_81 && (c.flags&RDPGFX_CAPS_FLAG_AVC420_ENABLED)) ||
      (c.version>=RDPGFX_CAPVERSION_10 && c.version<=RDPGFX_CAPVERSION_107 &&
       !(c.flags&RDPGFX_CAPS_FLAG_AVC_DISABLED));
    if (avc && (!selected || c.version>selected->version)) selected=&c;
  }
  if (!selected) {
    std::cerr << "RDP client does not support H.264 AVC420\n";
    s.failed=true; return ERROR_NOT_SUPPORTED;
  }
  RDPGFX_CAPSET cap=*selected;
  cap.flags=cap.version==RDPGFX_CAPVERSION_81 ? RDPGFX_CAPS_FLAG_AVC420_ENABLED : 0;
  RDPGFX_CAPS_CONFIRM_PDU confirm{&cap};
  auto rc=gfx->CapsConfirm(gfx,&confirm);
  s.caps=rc==CHANNEL_RC_OK;
  if (s.caps) std::cerr << "RDP H.264 AVC420 negotiated\n";
  return rc;
}
UINT Ack(RdpgfxServerContext *gfx,const RDPGFX_FRAME_ACKNOWLEDGE_PDU *ack) {
  auto &s=*static_cast<Session *>(gfx->custom);
  s.acknowledged=ack->frameId;
  s.frame_window.Acknowledge(ack->frameId,ack->queueDepth==SUSPEND_FRAME_ACKNOWLEDGEMENT);
  SetEvent(s.wake);
  return CHANNEL_RC_OK;
}
void SoundReady(RdpsndServerContext *sound) {
  auto &s=*static_cast<Session *>(sound->data);
  for (UINT16 i = 0; i < sound->num_client_formats; ++i) {
    if (audio_format_compatible(&s.pcm, &sound->client_formats[i]) &&
        sound->SelectFormat(sound, i) == CHANNEL_RC_OK) {
      s.audio_ready = true;
      std::cerr << "RDP PCM audio negotiated\n";
      return;
    }
  }
  std::cerr << "RDP client has no compatible PCM audio format; audio unavailable\n";
}
BOOL Key(rdpInput *input,UINT16 flags,UINT8 code) {
  auto &s=Get(input->context);
  if (!s.authenticated || !s.active) return TRUE;
  if (!s.keyboard.Update(flags,code)) return TRUE;
  HIDReport report;
  report.modifiers=s.keyboard.Modifiers();report.keys=s.keyboard.Keys();
  return s.input->Submit(std::move(report));
}
BOOL Sync(rdpInput *input,UINT32) {
  auto &s=Get(input->context);
  s.keyboard.Clear();
  return !s.input || s.input->Submit({});
}
BOOL Mouse(rdpInput *input,UINT16 flags,UINT16 x,UINT16 y) {
  auto &s=Get(input->context);
  if (!s.authenticated || !s.active || !s.width || !s.height) return TRUE;
  for (auto [flag,button] : {std::pair{PTR_FLAGS_BUTTON1,1},std::pair{PTR_FLAGS_BUTTON2,2},
                            std::pair{PTR_FLAGS_BUTTON3,4}}) {
    if (flags&flag) {
      if (flags&PTR_FLAGS_DOWN) s.buttons|=button;
      else s.buttons&=~button;
    }
  }
  HIDReport report;
  report.buttons=s.buttons;
  if (flags&PTR_FLAGS_WHEEL) {
    int rotation=flags&0x1ff;
    if (rotation&0x100) rotation-=512;
    report.kind=HIDReport::Kind::RelativeMouse;
    report.wheel=static_cast<std::int8_t>(std::clamp(rotation/120,-127,127));
  } else {
    report.kind=HIDReport::Kind::AbsoluteMouse;
    report.x=AbsoluteCoordinate(x,s.width);report.y=AbsoluteCoordinate(y,s.height);
    s.pointer_x=report.x;s.pointer_y=report.y;s.pointer_used=true;
    report.motion_only=(flags&PTR_FLAGS_MOVE) &&
      !(flags&(PTR_FLAGS_BUTTON1|PTR_FLAGS_BUTTON2|PTR_FLAGS_BUTTON3));
  }
  return s.input->Submit(std::move(report));
}
BOOL Activate(freerdp_peer *peer) {
  auto &s=Get(peer->context);
  if (!s.authenticated || !freerdp_settings_get_bool(peer->context->settings,FreeRDP_SupportGraphicsPipeline))
    return FALSE;
  s.active=true;
  s.frame_window.SetLimit(freerdp_settings_get_uint32(peer->context->settings,FreeRDP_FrameAcknowledge));
  std::cerr << "RDP activated; graphics channel joined="
            << WTSVirtualChannelManagerIsChannelJoined(s.vcm,"drdynvc") << '\n';
  return TRUE;
}
BOOL PostConnect(freerdp_peer *peer) {
  auto &s=Get(peer->context);
  if (!s.authenticated && !CheckCredentials(peer)) return FALSE;
  // Credential prompts can outlast graphics negotiation's timeout.
  s.graphics_started=std::chrono::steady_clock::now();
  if (!s.legacy_tls_writes) {
    auto callbacks=*freerdp_get_io_callbacks(peer->context);
    const auto writer=callbacks.WritePdu;
    auto *transport=freerdp_get_transport(peer->context);
    if (!writer || !transport) return FALSE;
    s.original_io=callbacks;
    s.transport_batch=std::make_unique<TransportBatch>(
      [transport,writer](wStream *stream) { return writer(transport,stream); });
    callbacks.WritePdu=[](rdpTransport *transport,wStream *stream) {
      return Get(transport_get_context(transport)).transport_batch->Write(stream);
    };
    if (!freerdp_set_io_callbacks(peer->context,&callbacks)) return FALSE;
  }
  s.hid=std::make_unique<AdminHID>(s.config.admin_socket,s.identity);
  s.input=std::make_unique<InputDispatcher>(
    [&s](const HIDReport &report,std::string &error) {
      bool sent=false;
      switch (report.kind) {
      case HIDReport::Kind::Keyboard:
        sent=s.hid->SendKeyboard(report.modifiers,report.keys,error);break;
      case HIDReport::Kind::AbsoluteMouse:
        sent=s.hid->SendAbsoluteMouse(report.buttons,report.x,report.y,error);break;
      case HIDReport::Kind::RelativeMouse:
        sent=s.hid->SendMouse(report.buttons,report.wheel,error);break;
      }
      if (s.diagnostics && report.kind==HIDReport::Kind::Keyboard) {
        const auto epoch=std::chrono::duration_cast<std::chrono::microseconds>(
          std::chrono::system_clock::now().time_since_epoch()).count();
        // No key codes, modifiers, text or credentials in diagnostic logs.
        std::cerr << "RDP keyboard delivered epoch_us=" << epoch << " ok=" << sent << '\n';
      }
      return sent;
    },
    [&s](std::string error) {
      std::cerr << error << '\n';s.failed=true;SetEvent(s.wake);
    },!s.legacy_input);
  s.gfx=rdpgfx_server_context_new(s.vcm);
  if (!s.gfx) return FALSE;
  s.gfx->rdpcontext=peer->context;s.gfx->custom=&s;s.gfx->CapsAdvertise=Caps;s.gfx->FrameAcknowledge=Ack;
  if (!s.gfx->Initialize(s.gfx,TRUE)) return FALSE;
  VideoInfo info;std::string error;
  if (!QueryVideoInfo(s.config.media_socket,s.identity,Codec::kH264,info,error)) return FALSE;
  if (s.config.audio_enabled && info.audio_available &&
      WTSVirtualChannelManagerIsChannelJoined(s.vcm,"rdpsnd")) {
    s.sound=rdpsnd_server_context_new(s.vcm);
    if (!s.sound) return FALSE;
    s.sound->data=&s;s.sound->src_format=&s.pcm;
    // FreeRDP owns and frees the advertised format array.
    s.sound->server_formats=static_cast<AUDIO_FORMAT *>(std::calloc(1,sizeof(AUDIO_FORMAT)));
    if (!s.sound->server_formats) return FALSE;
    s.sound->server_formats[0]=s.pcm;s.sound->num_server_formats=1;
    s.sound->latency=40;s.sound->Activated=SoundReady;
    // FreeRDP owns the audio worker and joins it before releasing the channel.
    if (s.sound->Initialize(s.sound,TRUE)!=CHANNEL_RC_OK) return FALSE;
  }
  return TRUE;
}
bool Configure(Session &s) {
  auto *settings=s.peer->context->settings;
  auto boolean=[&](FreeRDP_Settings_Keys_Bool key,BOOL value) {
    return freerdp_settings_set_bool(settings,key,value);
  };
  auto *cert=freerdp_certificate_new_from_file((s.data_dir+"/server.crt").c_str());
  auto *key=freerdp_key_new_from_file((s.data_dir+"/server.key").c_str());
  if (!cert || !key) { freerdp_certificate_free(cert);freerdp_key_free(key);return false; }
  // Settings take ownership of the certificate and key.
  if (!freerdp_settings_set_pointer_len(settings,FreeRDP_RdpServerCertificate,cert,1) ||
      !freerdp_settings_set_pointer_len(settings,FreeRDP_RdpServerRsaKey,key,1)) return false;
  return boolean(FreeRDP_NlaSecurity,TRUE) && boolean(FreeRDP_RdpSecurity,FALSE) &&
    boolean(FreeRDP_TlsSecurity,TRUE) && boolean(FreeRDP_SupportGraphicsPipeline,TRUE) &&
    boolean(FreeRDP_GfxH264,TRUE) && boolean(FreeRDP_GfxAVC444,FALSE) &&
    boolean(FreeRDP_GfxAVC444v2,FALSE) && boolean(FreeRDP_RemoteFxCodec,FALSE) &&
    boolean(FreeRDP_NSCodec,FALSE) && boolean(FreeRDP_UnicodeInput,FALSE) &&
    boolean(FreeRDP_CompressionEnabled,FALSE) &&
    freerdp_settings_set_uint32(settings,FreeRDP_ColorDepth,32);
}
void RunPeer(Session &s,const volatile std::sig_atomic_t &stop,const std::atomic<bool> &shutdown) {
  auto *peer=s.peer;
  peer->ContextSize=sizeof(Context);peer->ContextExtra=&s;peer->ContextNew=NewContext;
  if (!freerdp_peer_context_new(peer)) return;
  if (Configure(s)) {
    peer->SspiNtlmHashCallback=NtlmHash;peer->Logon=Logon;
    peer->PostConnect=PostConnect;peer->Activate=Activate;
    auto *input=peer->context->input;
    input->KeyboardEvent=Key;input->MouseEvent=Mouse;input->SynchronizeEvent=Sync;
    if (peer->Initialize(peer)) {
      while (!stop && !shutdown && !s.failed) {
        HANDLE events[64]{};
        DWORD n=peer->GetEventHandles(peer,events,59);
        if (!n) break;
        events[n++]=s.wake;events[n++]=WTSVirtualChannelManagerGetEventHandle(s.vcm);
        auto gfx_event=s.gfx ? rdpgfx_server_get_event_handle(s.gfx) : nullptr;
        if (gfx_event) events[n++]=gfx_event;
        if (s.camera) n+=s.camera->EventHandles(events+n);
        if (WaitForMultipleObjects(n,events,FALSE,s.camera ? s.camera->WaitMilliseconds() : 200)==WAIT_FAILED ||
            !s.Measure(s.peer_us,[&]{return peer->CheckFileDescriptor(peer);}) ||
            !s.Measure(s.channel_us,[&]{return s.FlushChannels(FALSE);})) break;
        if (s.active && WTSVirtualChannelManagerIsChannelJoined(s.vcm,"drdynvc")) {
          const auto state=WTSVirtualChannelManagerGetDrdynvcState(s.vcm);
          if (state==DRDYNVC_STATE_NONE) {
            if (!s.FlushChannels(TRUE)) break;
          } else if (state==DRDYNVC_STATE_READY && !s.opened) {
            s.opened=s.gfx->Open(s.gfx);
            if (!s.opened) break;
            std::cerr << "RDP graphics channel opened\n";
            if (s.config.camera_enabled)
              s.camera=std::make_unique<CameraBridge>(s.vcm, s.config.media_socket, s.identity,
                                                     peer->hostname, s.config.username);
          }
        }
        if (s.camera) s.camera->Poll();
        if (gfx_event && WaitForSingleObject(gfx_event,0)==WAIT_OBJECT_0 &&
            s.Measure(s.gfx_us,[&]{return rdpgfx_server_handle_messages(s.gfx);})!=CHANNEL_RC_OK) break;
        if (s.active && s.caps && !s.media) {
          std::string error;
          s.reporter=std::make_unique<SessionReporter>(s.config.media_socket,s.identity,
            peer->hostname,s.config.username,"rdp",Codec::kH264,error);
          if (!s.reporter->Ready()) break;
          s.media=std::make_unique<MediaSubscription>(s.config.media_socket,s.identity,
            s.config.video,s.sound!=nullptr,
            [&](std::vector<NalPacket> packets){s.Video(std::move(packets));},
            [&](NalPacket packet){s.Audio(std::move(packet));},
            [&](){SetEvent(s.wake);},
            [&](std::string reason){std::cerr << reason << '\n';s.failed=true;SetEvent(s.wake);});
          s.media->Start();
        }
        if (s.caps && !s.Measure(s.send_us,[&]{return s.SendMedia();})) break;
        s.Report();
        if (!s.caps && s.graphics_started &&
            std::chrono::steady_clock::now()-*s.graphics_started>std::chrono::seconds(15)) {
          std::cerr << "RDP H.264 negotiation timed out\n";break;
        }
      }
    }
  }
  if (s.media) s.media->Stop();
  s.camera.reset();
  peer->Disconnect(peer);
  // Session resources are released before its FreeRDP context below.
}
struct Server {
  const Config &config;const Identity &identity;const std::string &data_dir;
  const volatile std::sig_atomic_t &stop;
  std::thread worker;std::atomic<bool> done{true};
  std::atomic<bool> shutdown{false};
  ~Server(){shutdown=true;if(worker.joinable())worker.join();}
};
BOOL Accepted(freerdp_listener *listener,freerdp_peer *peer) {
  auto &server=*static_cast<Server *>(listener->info);
  if (!server.done) return FALSE;
  if (server.worker.joinable()) server.worker.join();
  server.done=false;
  server.worker=std::thread([&server,peer] {
    {
      Session session(server.config,server.identity,server.data_dir,peer);
      RunPeer(session,server.stop,server.shutdown);
    }
    freerdp_peer_context_free(peer);freerdp_peer_free(peer);server.done=true;
  });
  return TRUE;
}
}
bool RunServer(const Config &config,const Identity &identity,const std::string &data_dir,
               int listener_fd,const volatile std::sig_atomic_t &stop,std::string &error) {
  if (!WTSRegisterWtsApiFunctionTable(FreeRDP_InitWtsApi())) {
    error="cannot initialize RDP virtual channels";
    return false;
  }
  Server server{config,identity,data_dir,stop,{},true,false};
  auto *listener=freerdp_listener_new();
  if (!listener) return false;
  listener->info=&server;listener->PeerAccepted=Accepted;
  const bool opened=listener_fd>=0 ? listener->OpenFromSocket(listener,listener_fd) :
                                    listener->Open(listener,config.listen_address.c_str(),config.port);
  if (!opened) {freerdp_listener_free(listener);error="cannot open RDP listener";return false;}
  while (!stop) {
    HANDLE events[32]{};
    DWORD n=listener->GetEventHandles(listener,events,32);
    if (!n || WaitForMultipleObjects(n,events,FALSE,200)==WAIT_FAILED ||
        !listener->CheckFileDescriptor(listener)) break;
  }
  listener->Close(listener);freerdp_listener_free(listener);
  return stop;
}
bool CheckHealth(const Config &config) {
  std::string host=config.listen_address;
  if (host=="0.0.0.0") host="127.0.0.1";
  if (host=="::") host="::1";
  addrinfo hints{};hints.ai_socktype=SOCK_STREAM;addrinfo *addresses=nullptr;
  if (getaddrinfo(host.c_str(),std::to_string(config.port).c_str(),&hints,&addresses)) return false;
  bool ready=false;
  for (auto *a=addresses;a && !ready;a=a->ai_next) {
    int fd=socket(a->ai_family,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd<0) continue;
    int rc=connect(fd,a->ai_addr,a->ai_addrlen);
    pollfd event{fd,POLLOUT,0};int socket_error=0;socklen_t size=sizeof(socket_error);
    ready=rc==0 || (errno==EINPROGRESS && poll(&event,1,500)>0 &&
      getsockopt(fd,SOL_SOCKET,SO_ERROR,&socket_error,&size)==0 && socket_error==0);
    close(fd);
  }
  freeaddrinfo(addresses);return ready;
}
}
