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

Bound submitted but unacknowledged graphics frames as well as the pending
encoded queue: a writable TCP socket does not prove that the client can decode
at the source rate. Count frame IDs (including batched ACK progress), using a
window of at least eight frames and the negotiated acknowledgement allowance,
up to 64. Respect `SUSPEND_FRAME_ACKNOWLEDGEMENT` and resume accounting when the
client resumes ordinary acknowledgements. Stale/future IDs do not advance the
window, and unsigned ID distances handle wraparound.

While the window is full, continue reading input, channels and ACKs and sending
available audio. Wait for ACK progress without a busy wake event or disconnect
deadline, so an inactive client can resume. If pending H.264 overflows during
backpressure, defer the fresh-IDR request until transmission has room; discard
the invalid reference chain without repeatedly asking for IDRs while blocked.
`ONEKVM_RDP_LEGACY_FRAME_FLOW=1` disables this window for controlled comparisons.
Validate slow decoding, batched and suspended ACKs, pause/resume, reference-chain
recovery and fast-client throughput before deploying a flow-control change.

WinPR GetTickCount64 uses CLOCK_MONOTONIC_RAW, which differs from /proc/uptime.
Use paired WinPR/realtime samples and independently calibrated machine clocks
for transport latency analysis. The encoded-frame callback to client decode
boundary excludes HDMI capture, input forwarding and physical presentation;
it cannot establish full keyboard-to-screen latency.

## TLS writes

Batch complete transport PDUs during each virtual-channel flush, up to 64 KiB
per TLS write. FreeRDP splits dynamic-channel graphics into small channel PDUs;
encrypting each fragment separately adds TLS record and socket overhead on
small CPUs. Concatenating complete PDUs preserves TPKT lengths, dynamic-channel
fragmentation, channel order and the client's negotiated capabilities. Flush
the remainder before returning to the event loop; no timer or cross-iteration
delay is added. Outside a channel flush, writes pass through immediately.

Serialize all callback writes, retain the stock writer's stream ownership
contract, and propagate a write failure through the rest of the batch and
session. Restore the original callbacks before destroying the peer context.
The extra pending buffer is bounded at 64 KiB per session. The stock TLS layer,
authentication and cipher negotiation remain in use.

`ONEKVM_RDP_LEGACY_TLS_WRITES=1` disables batching for controlled comparisons.
Verify real large 1080p IDRs on the target CPU, fast and slow decoders, valid
images, FPS, latency and resource usage. A small simulated frame cannot expose
the resynchronization loop caused by an expensive large-frame flush.

## Input dispatch

FreeRDP input callbacks enqueue HID reports without waiting for the admin HTTP
API. A dedicated session worker forwards them in order. Consecutive absolute
motion reports with unchanged buttons share one pending position, paced at up
to 60 reports per second. Keyboard, button and wheel reports are barriers: they
preserve their order and flush any preceding motion without waiting for its
cadence timer. This follows VNC's separate pointer worker/coalescing approach
while keeping keyboard and pointer ordering in a single RDP queue.
Use eventfd/poll for worker wakeups and motion deadlines; timed C++ condition
variables have a known early-return failure on musl/RISC-V. Recompute the
deadline after every wake, and test cadence with a fast HID sink on the target.

The queue holds at most 128 reports. Overload or HID failure fails the session
instead of blocking its transport or silently losing an input release. On
disconnect, cancel pending actions and join the worker before sending neutral
keyboard/mouse reports; no late queued press may follow those releases.

`ONEKVM_RDP_LEGACY_INPUT=1` selects synchronous, uncoalesced input for controlled
comparisons using the same binary. It is unset in normal operation. Validate
bursts with a slow HID sink, keyboard/button/wheel ordering, queue overload and
disconnect release, as well as video throughput while input is active.
