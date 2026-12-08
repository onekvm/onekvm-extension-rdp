# OneKVM RDP

RDP server extension using FreeRDP 3.24.2. A client can view OneKVM's H.264 video
and control the attached computer with its keyboard and mouse. PCM audio is
available when the selected audio input is active. One client may connect at
a time.

Set the RDP username and password, select a bind address, then enable the plugin.
The default port is 3389; the default bind address is loopback. Credentials are
independent of the Web UI account. Connections use TLS with a persistent,
self-signed certificate. Set a password before starting the service.

Clients must support the RDP graphics pipeline with AVC420/H.264. Select H.264
in the device video settings before connecting. Audio playback requires RDP
audio redirection and an active input. In Windows Remote Desktop, choose
**Local Resources → Remote audio → Settings → Play on this computer**.
Clipboard, drive, printer and microphone redirection are unavailable.

Camera redirection requires a Core build with RDP camera support. To share a
client camera, enable the device's **USB camera** and the RDP
extension's **Camera redirection**. Before connecting with Windows Remote
Desktop, open **Local Resources → More → Video capture devices** and select
the camera to share. The controlled computer can open **OneKVM Camera**. The client must offer H.264 at
the resolution requested by the USB camera application. Close any web camera
share before using RDP camera redirection.

FreeRDP client example (the password is prompted):

```sh
xfreerdp3 /v:DEVICE:3389 /u:onekvm /sec:tls /gfx:AVC420 /cert:tofu
```

The server supports NLA/CredSSP with the configured RDP username and password.
Windows Remote Desktop can connect with its default security settings. Explicit
TLS clients can also authenticate through RDP Client Info.

Audio requires the PCM output documented in
`onekvm-core/docs/protocol-audio-v1.md`. The extension sends 48 kHz, signed
16-bit stereo PCM at approximately 1.54 Mbit/s before protocol overhead.

## Build

The component layer is `oe-recipes`. From `onekvm-distro`:

```sh
ONEKVM_DEBUG_WORKTREES=onekvm-extension-rdp,onekvm-core \
  make ONEKVM_MACHINE=onekvm-nanokvm build package onekvm-extension-rdp onekvm-core
```

The separate `onekvm-freerdp` package contains the server libraries; it excludes
desktop clients and codecs used for software video transcoding. Install the
extension and its runtime dependencies, then activate it with the normal
extension management interface. The extension is GPL-3.0-only; FreeRDP is
Apache-2.0.

Protocol lifecycle and timeouts: [session lifecycle](docs/session-lifecycle.md).
