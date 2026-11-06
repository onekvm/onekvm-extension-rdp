# OneKVM RDP

RDP server extension using FreeRDP 3.24.2. A client can view OneKVM's H.264 video
and control the attached computer with its keyboard and mouse. AAC audio is
forwarded from Core when the selected audio input is available. One client may
connect at a time.

Set the RDP username and password, select a bind address, then enable the plugin.
The default port is 3389; the default bind address is loopback. Credentials are
independent of the Web UI account. Connections use TLS with a persistent,
self-signed certificate. Set a password before starting the service.

Clients must support the RDP graphics pipeline with AVC420/H.264. Other video
codecs are rejected. Audio requires AAC-LC and the Windows 8 or newer RDP audio
channel; unsupported audio clients remain silent. No audio input is required for
video or keyboard/mouse control. Clipboard, drives, printer redirection and
microphone input are not provided.

FreeRDP client example (the password is prompted):

```sh
xfreerdp3 /v:DEVICE:3389 /u:onekvm /sec:tls /gfx:AVC420 /cert:tofu
```

The server supports NLA/CredSSP with the configured RDP username and password.
Windows Remote Desktop can connect with its default security settings. Explicit
TLS clients can also authenticate through RDP Client Info.

Core must include the PCM/AAC/Opus extension media interface documented in
`onekvm-core/docs/protocol-audio-v1.md`. H.264 is taken from the active OneKVM
encoder; select H.264 in device video settings before connecting. The plugin
does not start a second hardware capture pipeline or transcode video/audio.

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
