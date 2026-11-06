# RDP session lifecycle

A connection authenticates before negotiating H.264 graphics. With NLA/CredSSP,
FreeRDP verifies the configured RDP credentials before Client Info. The retained
authenticated state also permits clients that omit the Client Info password.
Explicit TLS connections authenticate when Client Info reaches PostConnect.

Start the 15-second H.264 negotiation timeout in PostConnect after successful
authentication. Do not measure it from TCP accept: mstsc can establish a
connection before the user finishes a credentials prompt. Time spent entering
credentials must not consume the graphics negotiation budget. FreeRDP continues
to manage transport and authentication failures.

After activation, open the dynamic graphics channel and require AVC420/H.264
capabilities before starting a Core media subscription. Reject unsupported
clients and retain the bounded graphics negotiation timeout for clients that
fail to complete graphics setup after authentication.

For regression verification, delay a real client's NLA token by more than 15
seconds after TCP/TLS connection, then authenticate successfully. Require H.264
negotiation and a decoded image. Also verify incorrect credentials are rejected,
NLA accepts omitted Client Info passwords, TLS clients still connect, and clients
without H.264 capabilities are rejected.

## Encoded video dispatch

Core-to-extension video uses the memfd/eventfd shared ring when the producer
supports it, with framed Unix-stream fallback for older producers. A memfd
transport does not remove the compressed-packet copies required by RDP/TLS.
The plugin does not decode or re-encode H.264.

Keep up to 16 compressed access units and at most 8 MiB in the pending video
queue. A large IDR can take longer to fragment and flush than four frame
intervals. Overflowing a four-frame queue during that transient repeatedly
requests IDRs, increasing encoding/transport work and preventing the queue from
recovering. Preserve coded reference order; do not skip arbitrary P frames.
An overflow still discards the pending chain and requests a fresh keyframe.

Dispatch one access unit per event-loop iteration, then return to input and
virtual-channel processing before taking the next unit. Keep the wake event set
while more video remains queued. This prevents one accumulated batch from
monopolizing the virtual-channel flush path. The RDP StartFrame timestamp is
captured when the encoded access unit enters the plugin, before packet assembly
and queuing, using WinPR's monotonic raw clock.

For diagnostics, set `ONEKVM_RDP_DIAGNOSTICS=1` in the RDP service environment.
The once-per-second report includes input/sent/acknowledged/dropped frames,
keyframes, stage durations, queue mode, and paired WinPR tick/realtime samples.
It is disabled by default. `ONEKVM_RDP_LEGACY_VIDEO_QUEUE=1` selects the former
four-frame/batch-dispatch behavior for controlled comparisons; unset it for the
normal bounded burst queue and single-frame dispatch. Neither variable changes
Core's encoder settings. Do not use diagnostic or legacy overrides as permanent
device configuration.

WinPR GetTickCount64 uses CLOCK_MONOTONIC_RAW, which differs from /proc/uptime.
Use paired WinPR/realtime samples and independently calibrated machine clocks
for transport latency analysis. The encoded-frame callback to client decode
boundary excludes HDMI capture, input forwarding and physical presentation;
it cannot establish full keyboard-to-screen latency.
