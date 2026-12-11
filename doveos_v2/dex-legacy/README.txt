DeX (legacy) native Linux USB prototype
=====================================

Purpose
-------
Implement the original Samsung DeX for PC USB path for the owner's Android device,
separately from DoveDeX. The desktop transport does not use scrcpy or ADB.
The separate read-only ADB diagnostic tool is not part of this transport.

Right-click and compatibility candidate (2026-10-31)
--------------------------------------------------
Right-click uses two coincident UIBC touch contacts. Movement now retains both
contacts until release. Local physical button masks reconcile a missed release
before subsequent movement/clicks; focus loss releases held buttons. A replaced
UIBC channel receives releases for gestures tracked before the disconnect.
Targeted offline regression checks and cross-builds are recorded separately;
physical right-click acceptance on the dock remains pending.

The first candidate failed physical right-click testing. A further original
Mac-code check found the two-contact identity order was wrong: Samsung's
UIBCDoubleMouseMessage appends id 1, x0/y0, then id 0, x1/y1. Our earlier
encoder and test assumed 0 then 1. The corrected encoder follows the original
byte order for right down/up and held motion. It still requires a live retest.

The launcher shows Samsung's eligible DeX for PC range: One UI 1.x-6.x,
depending on model/update. Android device requires Android 10 / One UI 2.x; only the
owner's actual Android device has been verified here. One UI 7 or later removes DeX for
PC; tablets are not supported by that service. Open DoveDeX offers the separate
scrcpy-based alternative; desktop capabilities remain phone-dependent.
https://developer.samsung.com/samsung-dex/how-it-works.html
https://www.samsung.com/us/support/answer/ANS10001955/

Input and large-frame response update (2026-10-27 candidate)
-----------------------------------------------------------
One asynchronous usbfs IN request lets local input wake the protocol loop
without waiting for another USB packet. Protocol handling stays single-threaded;
the existing output worker and Samsung USB-padding handling are preserved.
Host and ARM tests cover ownership, unplug/errors, short reads and a real
keyboard-socket wake while the USB request remains pending.
On the actual dock, the current input update measured about 0.33–0.44 ms
mean local queue wait; the old loop had 20.8–23.4 ms maximum waits. These
are local software timings, not independently measured click-to-screen delay.
The original parser video path still buffers about 150 ms, explaining why
app highlights and typed characters can appear late despite immediate input.

The app-local FFmpeg 4.2.7 demux library retains original PES timestamps while
allowing a 3 MiB assembly limit. This exceeds the current hardware decoder's
2.5 MiB compressed-input buffer. Default MPEG-TS behavior remains 200 KiB in
parser mode. PES-direct is an opt-in candidate; the other applications'
libraries are unchanged. Original and generated large-frame recordings decode
to identical pictures and audio in parser/PES modes. The generated file includes
a 1.54 MiB keyframe; the old limit produces 14 untimestamped continuations.
See FFMPEG-SOURCE.txt and the corresponding-source release bundle.
Live response, full-screen playback and memory acceptance are pending.
The first new-library trial regressed during startup: missing AAC input
probing buffered seconds of media. Stable parser video was restored while
retaining async input. The corrected library must pass a nonseekable startup
comparison against the original runtime before another live PES trial.

Latest physical acceptance, 2026-10-27
------------------------------------
The parser playback path stayed connected while the owner played YouTube,
entered and left full screen twice, then continued for another minute.
Picture, sound and mouse were accepted. Keep parser as the default: the
experimental PES-direct path still needs safe handling of large video frames
split across timestamped and untimestamped demux packets.

After restarting, if Start now never appears, first wake and unlock the phone.
If its DeX service still refuses the connection, reconnect only the phone USB
while it is unlocked, then immediately click Start DeX and accept Start now.
This restored the actual Android device session after unlocking alone did not.

Verified on the actual Android device and HP Lap Dock
------------------------------------------
* Discover only the Samsung CONN interface; leave MTP and ADB interfaces alone.
* CONN protocol/configuration and TCP channel forwarding.
* Three-step stock mutual authentication, session-key derivation and encrypted
  TerminalInfo / ChangePSSState exchange.
* Stock IDC connection, callback channel and screen-service activation.
* RTSP/WFD negotiation, SETUP/PLAY, USB-forwarded RTP MPEG-TS reception.
* An early sample decoded to 83 black H.264 frames. A later native capture
  decoded cleanly to 292 H.264 frames at 1920x1080, 30 fps, plus 12 seconds of
  48 kHz stereo AAC. A decoded frame visibly shows the real Samsung DeX desktop;
  the phone also sent KMS StartStreaming state 4 (desktop ready).
* Replaced blocking read/ACK/write alternation with a bounded output worker.
  Subsequent capture completed with clean protocol/channel teardown.
* Added ChangeKMSState and native KMS v3 handshake/feature exchange; the phone
  reports mKMSServiceState=1.
* Corrected IDC startup ordering. Each IDC command needs a fresh TCP connection;
  the phone also returns the first reply before its connection callback finishes.
* Added periodic IDC ALIVE requests. Actual phone responses verified.
* Repeated live-start delivery was being lost when the second forwarding
  configuration opened too early on the same phone command port. Keepalive
  forwarding now waits until Android retires the one-shot screen command.
  The current phone log confirms ENABLE_SCR_SHR and Show Popup.
* The live Realtek broker decoded H.264 1920x1080 at 30 fps with
  CPU_video_decode=0, displaying 3,529 frames with zero late-frame drops during
  a two-minute trial. Maximum presentation gap was 35.701 ms and maximum
  lateness 3.118 ms. Audio delivered 5,652,724 stereo frames at about 48 kHz.
  The GTK cursor recorded 1,079 movements. These are software observations;
  physical picture, sound and input acceptance is still pending.
* Startup audio no longer overflows: discard packets before the first video
  timestamp and open the audio output before starting video feed.
* The bounded trial originally stopped its USB media before notifying the
  frontend, producing a read timeout at the end despite clean display-buffer
  retirement. The transport now signals the frontend before planned teardown;
  this change compiles and passes host/ARM protocol checks; live retest pending.
* Reconnecting the Android device exposed another startup failure: authentication and
  KMS succeed, but the IDC connection receives no response and the phone stays
  in Wimp READY. A 1.5-second listener-start delay did not resolve it. The
  current RAM trial closes/reopens IDC with a new local socket ID, at most
  three attempts with five-second reply deadlines. All three connections
  received USB/TCP acknowledgement but no IDC response. The trial exited and
  left DoveOS/display ownership intact. Restarting/unlocking the Android device restored
  IDC and its casting prompt. The user accidentally cancelled that prompt;
  a later retry streamed again. The underlying listener stall is unresolved.
* User confirmed a visible working desktop, but no mouse control and a cutoff
  after about 20 seconds. The measured cutoff was FFmpeg's 192 KiB UDP FIFO
  overrun during a video burst; the FIFO is now bounded to about 3 MiB with a
  requested 1 MiB socket receive buffer. Live retest passed 27 seconds with
  813 displayed frames and no late-frame drops; longer acceptance pending.
* Original Windows logs explicitly select UIBC for DeX mouse input. Samsung's
  phone code ignores ordinary move/left-up KMS mouse callbacks. Added the
  original Mac UIBC packet layout, negotiated RTSP port parsing and native
  USB TCP forwarding configuration 10. On hardware the source selected port
  44797, the UIBC connection succeeded and 968 mouse packets were sent. The
  user confirmed mouse, keyboard and screen operation, while requesting more
  control tests. Sound is not yet tested. Wheel remains on native KMS.
* The first UIBC trial displayed 1,191 frames without late-frame drops and
  reached about 40 seconds without a FIFO overrun, then reported an exchange
  failure without a detailed reason. A subsequent diagnostic trial reached
  about 79 seconds / 2,359 displayed frames with no late-frame drops or FIFO
  overrun. Its bounded sample is correctly framed: Samsung sent the normal
  SCR_SHR_ENABLED -3 disconnect event. The user confirms choosing Exit DeX
  inside Samsung's desktop. The callback had incorrectly treated this normal
  exit as malformed data; it now requests a clean player/USB shutdown.
  Earlier undiagnosed exchange failures are not independently resolved.
* User subsequently clarified that sound worked in DeX before and still
  works now. Picture, mouse, keyboard and sound are physically confirmed.
  Direct dock tones also passed. PCM peak/RMS diagnostic reporting remains
  available without saving private audio.

Accepted preview
----------------
A separate SDK launcher is installed as Start -> Programs -> DeX (legacy).
Its window was captured and visually inspected on the actual dock. Package
checksums and USB detection passed using the normal desktop loader, without
requiring the debug runtime. Picture, mouse, keyboard and audio are confirmed.
The installed launcher uses sessions with no two-minute trial limit; Start now
is still required on the phone. Startup has a ten-minute deadline and teardown
has a ten-second bound. Original diagnostic runs retain their 120-second
default. The user accepted starting from the installed launcher and choosing
Exit DeX: the launcher returns with DeX stopped and a working DoveOS pointer.
That run displayed 1,179 frames, dropped zero, sent 758 UIBC events, carried
non-silent PCM audio and ended with player failed=0 / launcher exit=0.
All playback helpers exited, decoder buffers retired and display ownership
was released. The launcher remains open for use.

Implementation
--------------
* KMS keyboard/wheel and UIBC mouse encoders, based on the original clients,
  connected to an SDK GTK input window.
* A live frontend derived from DovePlayer's tested broker client. It demuxes a
  single live MPEG-TS source, queues AAC in a bounded packet queue, uses a common
  media clock, and sends compressed H.264 to the existing Realtek broker. No
  software video decoder is used. Its longer initial probe was checked against
  the actual nonseekable sample: Samsung sends audio before the first video.
* Parser tests for fragmented KMS and RTSP, malformed frames and session cleanup.

Remaining before a general release
----------------------------------
1. Longer moving-video/idle acceptance and broader phone compatibility.
2. Resolve repeat-start reliability after Samsung closes its main service;
   some failed sessions currently require a phone USB reconnect.
3. Complete detailed input checks: scrolling, alternate mouse buttons and
   held-key release on disconnect. Basic clicks and typing are accepted.
4. Verify Ctrl+Alt+Shift+Q, USB removal and permission cancellation return safely.
The separate SDK preview package and Start entry are installed and accepted.

Input-delay investigation - 2026-10-26
--------------------------------------
The user reported mouse and keyboard response delay during native DeX. The
baseline run displayed 26,154 frames over about 872 seconds with zero dropped
frames and ended cleanly. The decoder remains the existing Realtek hardware
H.264 / original-buffer VOUT path; no decoder replacement was made.

The file-player-derived frontend had a fixed 200 ms startup presentation
delay and preserved old probe packets on its playback clock. The new build:
* Uses a 30 ms presentation offset and anchors startup near the latest video
  PES timestamp received over USB, with an 80 ms live-edge allowance.
* Still decodes reference/preroll video but skips stale presentation/audio
  instead of showing a backlog of old frames after stream discovery.
* Reports incoming-video-to-presentation buffering and local input queue
  waiting time. Input timestamps stay local; Samsung's wire packets do not
  change. No private keyboard text or video pixels are recorded by timing.
* Retains the larger bounded UDP burst FIFO and existing buffer ownership.

Host and ARM parser/input tests, including TS PTS/adaptation/error cases,
passed. Installed package checksums passed. Physical responsiveness and
lip-sync comparison of this update remain pending; it is not yet recorded
as a confirmed delay fix. Previous package:
/media/usb0/DoveOS-v2/Backups/DeX-Legacy-latency-c6a158962c3b.
Evidence: input-delay-live-20261026.txt, latency-update-install-result.txt,
latency-update-baseline.sha256 and latency-trial-*.txt in local analysis.

First latency-update feedback: keyboard response improved, with a small
remaining delay. Mouse pointer was visible but clicks stopped. Measurements
show 20-24 ms maximum local input waiting and about 150 ms of incoming-video
to-presentation buffering. These are separate measurements, not a complete
end-to-end phone input-latency benchmark. Initial preroll drops occurred;
the observed ongoing drop count stayed at 29 while frames continued at 30 fps.

The live log identified a disconnected UIBC mouse channel followed by a new
Samsung RTSP-announced port. The client only opened that channel once. A
follow-up build now closes/reopens that configuration with the current port,
handles temporary connection failures with bounded retries, and avoids
clobbering a pending reconnect with stale disconnect notifications. Extra
GTK double/triple-press markers are ignored so they do not generate premature
button releases. Dynamic RTSP port-change/disable tests and host/ARM builds
pass. The user subsequently confirmed mouse movement and clicks improved,
with a small remaining delay they consider acceptable.

Decoder review (read-only): the captured Samsung stream is H.264 High,
level 4.0, has_b_frames=0, refs=1. Current video uses Realtek OMX/libvpu and
original hardware-owned VOUT buffers. No decoder replacement or vendor
decoder configuration change was made. The measured buffering includes
demux, decoding, scheduling and display; it does not isolate decoder time.

DeX-selected pointer shapes (2026-10-26):
Samsung MOUSE_CURSOR_CHANGE notifications now select a locally drawn shape.
MOUSE_CURSOR_ID and IS_NIGHT_MODE are parsed with bounded validation. The
phone chooses arrow, hand, text, resize and other standard states; the local
DoveClassicCursor theme supplies pixels and hotspots. Movement remains independent
of the video clock. Hidden-pointer requests are honored; unknown IDs and
missing images fall back to an arrow. Only the old cursor rectangle is
cleared, with clipping on all four screen edges. Leaving DeX releases the
overlay through the existing display-owner cleanup.

The streaming helper resolves cursor assets through the mounted desktop
root, because it runs outside that chroot. Its theme environment affects
only this helper. A read-only on-dock check resolved all 22 mapped cursor
images at 32x32 with their hotspots. Fragmented cursor notifications,
unchanged notifications, hidden requests and malformed IDs/booleans passed
host and ARM tests. On 2026-10-27 the user confirmed the pointer shapes,
clicks and return all worked excellently. Local motion has no noticeable
delay; remote app highlighting still appears slightly later.

HEVC assessment: this native Samsung USB session currently negotiates and
delivers H.264. The working Realtek hardware H.264 decoder is retained.
Changing the receiving decoder cannot turn H.264 packets into HEVC; the
phone and transport must negotiate and supply that codec too. HEVC has not
been demonstrated on this legacy path, nor shown to reduce its delay.
Two live native USB capability offers on 2026-10-27 (HEVC with legacy fallback,
then HEVC-only) produced no video. The phone explicitly logged that its source
does not support codec 2 and has no common video format with the HEVC-only
offer. Android rejected an ordinary temporary HEVC property enable; the
original empty property value was verified afterward. This is a source
configuration limit in the tested setup, not a universal hardware verdict.
The installed H.264 package was kept intact; no HEVC playback benefit measured.

Lower-delay trial and USB padding (2026-10-27):
PES-direct demux removes a 33.333 ms H.264 parser lookahead in the private
recording. All 292 decoded pictures and 572416 audio samples matched the
ordinary parser's decoded hashes. Filler-only NAL12 PES packets are omitted;
mixed, picture, configuration and EOS packets are retained. NOFILLIN leaves
start_time unset, so the player now preserves the first packet and derives
the playback epoch from its actual PES timestamp. The first live attempt
exposed this missing epoch (black video); that clock issue is corrected.

The corrected live run displayed 977 frames at about 30 fps. Measured dock
buffering was roughly 118-125 ms instead of about 150 ms. The source-to-screen
delay has not been independently filmed, and physical A/V acceptance of this
change is still pending. Default playback remains parser mode; a RAM-only
demux-mode file can select pes for a controlled trial.

That run ended on USB framing, not a decoder failure: the private failure
sample is exactly one 0x5a byte followed by an intact 444-byte CONN message.
Samsung's original Mac USB writer explicitly appends 0x5a to max-packet-
aligned batches to avoid a USB zero-length packet. The receiver now accepts
that exact byte only between messages and before a valid next header. It
does not scan past arbitrary corruption or remove padding inside payloads.
Outgoing aligned transfers now use the same padding, while CONN lengths and
acknowledgements retain their original message sizes. Fragmentation and
strict-rejection tests pass on host/ARM; the exact observed failure sample
also replays unchanged across nine fragmentation sizes. Live acceptance of
the padding fix is pending. Earlier USB-timeout theories are unproven and
are not the explanation for this captured padding-byte failure.

Deployment
----------
Installed under /media/usb0/DoveOS-v2/DeX-Legacy, with verified files.sha256.
Helpers stage into /tmp/dex-legacy-native; the UI stages into /tmp/dex-legacy-ui.
DesktopLayout/arrange-menu.sh adds its Start entry when the package is present.
Desktop icons remain as previously selected. No firmware or existing DoveDeX
package changes. Menu rollback copies are in
/media/usb0/DoveOS-v2/Backups/DeX-Legacy-67e36516ebed.
App sessions run until Exit DeX, Stop, the local shortcut or disconnect.
Diagnostic logs rotate at 512 KiB per file, retaining a 256 KiB previous tail.
Build with build.sh in WSL Ubuntu-20.04; artifacts include a native ARM client.
The local analysis/dex-legacy-20261022 directory contains private captures and
diagnostics. They must not be included in a public release.

Evidence
--------
native-session-1.txt: encrypted main session and clean close.
native-idc-1.txt: IDC negotiation.
native-receiver-status-2.txt: RTSP source OPTIONS gate.
native-media-status-3b.txt: capture, clean channel close, output worker peak.
media-1792701777-22482.ts: private 5-second media sample (black video frames).
phone-during-kms.txt: real KMS service connected.
phone-wfd-reconnect-control.txt: phone reaches user confirmation.
native-media-status-10.txt: periodic ALIVE response verified while waiting.
native-away-media-result.txt: real KMS desktop-ready notification and capture.
media-1792703026-28070.ts: private native desktop/audio sample, decoded cleanly.
native-desktop-frame.png: private decoded image of actual Samsung DeX desktop.
live-status-*.txt / phone-*.txt: live-viewer startup investigation, not acceptance.
live-status-4.txt: hardware decoder initialization and safe retirement;
  zero presented frames, bounded audio queue failure.
live-status-5-allowed.txt: actual hardware presentation and audio flowing.
live-status-6.txt: 3,529 displayed frames, zero dropped; two-minute trial ended,
  decoder buffers retired, no leftover player processes/display ownership.
live-status-7-wait.txt / usb-after-live-6.txt: repeat could not start because
  Android device no longer enumerated; kernel recorded its USB disconnect.
live-status-16-stream-check.txt: 20-second cut-off traced to UDP FIFO overrun.
live-metrics-uibc-1.txt: negotiated UIBC TCP port and mouse sending confirmed.
live-metrics-uibc-2.txt: 1,191 frames displayed, then undiagnosed exchange failure;
  clean decoder retirement. User confirms mouse/keyboard/screen work.
live-metrics-framing-4.txt / live-15-failure-tail.txt: 2,359 frames displayed;
  normal Samsung Exit DeX event was incorrectly classified as a protocol error.
private-framing-failure.bin: bounded private sample, correctly framed CONN
  callback plus close; no malformed bytes demonstrated in this run.
install-preview-result.txt: package/USB validation and persistent installation.
installed-ui-preview.png: actual launcher client window, visually inspected.
installed-launcher-clean-exit.txt: accepted launcher run and clean teardown;
  1,179 presented frames, zero dropped, measured PCM signal and exit status 0.
phone-wfd-live-latest.txt: current ENABLE_SCR_SHR / stock Show Popup request.

Decoder output delay finding (2026-10-28, offline; not yet live-tested)
-----------------------------------------------------------------------
Existing session logs show frames never wait for their presentation slot;
about 115 ms is spent between submitting a compressed frame and receiving the
decoded frame. The stock Realtek decoder opens the VPU with display reordering
enabled and returns each picture 3-4 frames late, although Samsung's stream
(POC type 2, max_num_reorder_frames 0) never reorders. The stock component has
an unused "disable reorder" switch. An opt-in, RAM-only trial mode now asks the
DovePlayer broker to set that switch in its own process after verifying the
exact decoder build; default playback is unchanged. Enable for one session by
writing "low-delay" to /tmp/dex-legacy-native/decoder-mode before Start.
Built and tested offline only; the installed package was not changed.
Evidence: analysis/dex-decoder-delay-20261028/RESULTS.txt.
Live result (2026-10-28, later): the switch applied on the dock and the vendor
decoder confirmed "disable reorder", but submit-to-output time stayed about
120 ms. Reordering is not the main cause; the expected gain did not happen.
See analysis/dex-decoder-delay-20261028/LIVE_TRIAL_20261028.txt.
