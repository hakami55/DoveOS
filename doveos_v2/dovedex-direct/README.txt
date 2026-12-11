DoveDeX Direct -- independent Wireless DeX prototype

Current physical result: the owned Android device discovered DoveDeX Test, formed a
Wi-Fi Direct group, negotiated RTSP PLAY and sent valid RTP/MPEG-TS while HP's
receiver was paused and the phone USB port was empty. See the dated evidence
under analysis/dovedex-independent-wfd-20261107. G1 boot qualification is unchanged.

Bounded video-only playback: visible picture/colours confirmed; recovery and
smoothness qualification remain incomplete.
The receiver validates RTP and sends MPEG-TS only to a loopback UDP socket.
The ARM FFmpeg demux client feeds the existing hardware decoder through a
private broker derived from the previously tested exit-safety candidate.
Playback advertises H.264 720p30, mutes audio and has no dock input forwarding.
The existing hardware decoder configuration is unchanged; no HEVC or lower
latency claim. No screen content is saved. This is not an installed app.

Build using the existing WSL toolchain:
  sh doveos_v2/dovedex-direct/build.sh
  sh doveos_v2/dovedex-direct/build-playback.sh
Run from the top folder of the DoveOS source (WSL or Linux).
Offline tests cover protocol forwarding/rejection, station recovery, lifecycle
retention and an actual ARM demux pipeline with a synthetic fixture/fake broker.
Those tests do not prove physical GPU/video output or recovery.

Live staging is controlled by analysis/dovedex-independent-wfd-20261107/
stage_trial.py --playback and run_trial.py. Every stage is unique in dock RAM.
The owner-approved follow-up confirmed visible video. Sustained automatic
network restoration remains a blocker; no further live trial is running.
No persistent boot, firmware, phone setting or installed package is changed.

Lifecycle constraints:
- Pinned authenticated wired SSH, known owned Android device P2P identity, idle HP receiver,
  no active display session, and healthy station address/route/router reachability
  are required before takeover. Unknown state fails before mutation.
- Pause the exact HP receiver and station monitor using PID plus start time;
  disconnect station association temporarily so the single radio serves P2P.
- Preserve the known idle HP p2p0 address 192.168.49.200/24, if present, with
  carrier zero and idle supplicant. Reject other addresses or active groups.
- Accept only the expected peer, acquire P2P client DHCP without default/DNS
  changes, then start private playback and independent RTSP/RTP.
- Playback is bounded to 60 seconds (90-second absolute startup/play deadline).
  An independent guard handles owner loss/deadline. Local UDP forwarding never
  blocks RTSP; media-sink failure stops the trial.
- Stop client and require hardware broker teardown/reaping before returning
  display ownership. Never forcibly kill a retained hardware owner or remove
  its marker. Keep HP paused and the trial ownership record on failed recovery.
- Restore P2P settings/address and station association. If needed, request one
  normal renewal only from the saved verified DHCP process, then verify IP,
  default route and router ping. Failed recovery is explicit and retains owner.

Latest result (7 November 2026):
Timed repeat produced the real Samsung DeX desktop with taskbar, confirmed by owner after an initial phone warning. Independent RTSP PLAY was reached at 762 ms from receiver start; M4 receipt/reply both at 498 ms. 24,005 RTP packets, 148,940 TS packets, 28,000,720 media bytes; two sequence gaps and no malformed packets. Player presented 1,570 frames, zero presentation drops, max gap 50.787 ms, 52.567 seconds media, failed=0. No claim that input latency is fixed; input/audio still disabled. Owner corrected initial return report and explicitly confirms DoveOS pointer and Start work. Hardware teardown was automatic. Network settlement flagged a failure, but exact original P2P address/carrier, station route and router reachability were subsequently healthy; read-only late verifier released only the trial control record, with no network changes or hardware-marker removal. Later router3/3 and normal route passed. Therefore automatic settled-network acceptance is still incomplete, not a total desktop freeze. Local policy now distinguishes station-probe loss from P2P mutation and waits within its existing bound; 15 policy plus8 lifecycle tests pass, including transient probe loss, persistent failure and unknown address/owner. Not staged or tested during a new live return. Earlier M4 timeout remains intermittent and its transport cause unproved. No live trial running; installed packages, boot and phone settings unchanged; G1 unchanged.
See analysis/dovedex-independent-wfd-20261107/TIMED_VIDEO_RESULT-20261107T020252Z-e1079f.txt

FULL SUPPORT CANDIDATE (7 November 2026, offline; NOT yet live-tested)
---------------------------------------------------------------------
Goal: complete wireless DeX on the independent receiver: picture, sound,
dock mouse/keyboard, sessions without a time limit, stable radio.
* Audio: playback offers AAC 48 kHz stereo (Samsung chose AAC with HP's
  receiver; the accepted DeX (legacy) player decodes it). Session mode starts
  the verified DovePlayer audio service through audio-route.sh, as legacy does.
* Input: receiver offers UIBC (GENERIC Keyboard/Mouse/MultiTouch, HIDC
  Keyboard/USB, the exact list HP's receiver offered), parses the phone's M4
  port/setting, opens the UIBC TCP channel after PLAY and reconnects if the
  phone drops it. input.c (derived from dex-legacy/live_input.c) captures the
  dock keyboard/touchpad. Mouse uses the accepted Samsung layout from
  dex-legacy/uibc.c (two-contact right click). Keyboard uses HID boot reports
  (all keys incl. arrows/F-keys/modifiers, 6-key rollover); generic character
  keys only if the phone declines HIDC. Wheel uses HP's generic scroll layout.
  Packet layouts: uibc_direct.h, decoded from HP wfd_dfb send functions.
* Stability: IDR request (wfd_idr_request) after RTP loss, at most 1/1.5 s;
  15 s media-loss timeout; P2P find and extended listen stopped once the group
  starts (both were taking the radio to 2462 MHz during 5220 MHz sessions,
  including the run whose M4 reply was lost).
* Session mode: DOVEDEX_SESSION=1 runs until Exit DeX on the phone, phone
  disconnect, Ctrl+Alt+Shift+Q on the dock, or an optional 60-3600 s bound.
  The guard still restores if the owner process disappears.
Offline validation: 8 legacy + 4 UIBC fake-phone receiver sessions on host
and ARM/QEMU (exact UIBC bytes, reconnect, IDR, phone/locally ended sessions);
uibc_direct table/state checks; 4 ARM demux cases incl. unlimited AAC session
with fake audio service; 9 cleanup, 10 station, 15 settlement, negotiation and
event tests. Live dock/phone acceptance is pending.
Build: build.sh, build-playback.sh, build-input.sh (WSL).
Live tools: analysis/dovedex-direct-full-20261107/stage_session.py, run_session.py.

References:
https://w1.fi/wpa_supplicant/devel/ctrl_iface_page.html
https://github.com/albfan/miraclecast
https://github.com/sergioconquense-del/receptor-dex
https://android.googlesource.com/platform/frameworks/av/+/1b92868/media/libstagefright/wifi-display/VideoFormats.cpp
Reused source provenance and candidate hashes: reused-sources.json.
No original HP receiver binary is redistributed by this prototype.
