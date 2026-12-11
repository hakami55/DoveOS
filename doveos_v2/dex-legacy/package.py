"""Assemble only distributable native app files; exclude research captures."""
from pathlib import Path
import argparse, hashlib, tarfile
HERE=Path(__file__).resolve().parent
OUT=HERE/'artifacts'/'package'
OUT.mkdir(parents=True,exist_ok=True)
files={
 'transport':HERE/'artifacts/dex-legacy-usb-armhf',
 'player':HERE/'artifacts/dex-legacy-player',
 'input':HERE/'artifacts/dex-legacy-input',
 'ui':HERE/'artifacts/dex-legacy-ui',
 'libcrypto.so.0':HERE.parent/'artifacts/dovedeX-libcrypto.so.0',
 'libavformat.so.58':HERE/'artifacts/libavformat.so.58',
 **{name:HERE/name for name in ['FFMPEG-SOURCE.txt','FFMPEG-LGPL-2.1.txt','ffmpeg-mpegts-packet-limit.patch','GPL-2.txt']},
 **{name:HERE/name for name in ['live.sh','run.sh','launch.sh','DeX-Legacy.desktop']},
}
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--base-package',type=Path,help='Preserve unchanged files from a verified package for an input/UI-only update.')
args=parser.parse_args()
if args.base_package:
    baseline=args.base_package.resolve()
    for line in (baseline/'files.sha256').read_text().splitlines():
        digest,name=line.split(None,1);name=name.strip()
        if Path(name).name!=name:raise ValueError('Invalid baseline package path')
        if hashlib.sha256((baseline/name).read_bytes()).hexdigest()!=digest:
            raise ValueError('Baseline checksum mismatch: '+name)
    files={name:path if name in {'transport','input','ui'} else baseline/name for name,path in files.items()}
for name,path in files.items():
    data=path.read_bytes()
    if name.endswith('.sh'):data=data.replace(b'\r\n',b'\n')
    (OUT/name).write_bytes(data)
(OUT/'README.txt').write_bytes(b'''DeX (legacy) Preview
Original Samsung DeX for PC USB protocol, separate from DoveDeX.

Phone compatibility (Samsung's DeX for PC service, not a full app test matrix):
Eligible phones on One UI 1.x-6.x, depending on model and software update.
Android device needs Android 10 / One UI 2.x; the owner's Android device is physically verified.
One UI 7 or later removes DeX for PC. Use Open DoveDeX as an alternative;
DoveDeX desktop capabilities depend on the phone, and not all models have DeX.
Tablets are not supported by Samsung's DeX for PC service.
Sources: https://developer.samsung.com/samsung-dex/how-it-works.html
https://www.samsung.com/us/support/answer/ANS10001955/

2026-10-31 revised input candidate: right-click uses Samsung's contact order
(id 1 then id 0). Keep both right-click contacts during movement;
recover missed physical button releases and release held gestures on channel
reconnect. The first candidate failed physical testing; the corrected contact
order passes offline checks and still requires physical acceptance.

Connect and unlock a compatible Samsung phone, click Start DeX and accept
Start now on the phone. Use Exit DeX inside Samsung's desktop to return.
Ctrl+Alt+Shift+Q is also available as a local exit shortcut.

Verified with the owner's Android 10 Samsung phone: picture, mouse, keyboard
and audio. H.264 hardware decoding accepts 1080p30; output stays at 720p.
DeX chooses pointer shapes; DoveOS draws them locally using its cursor theme.
Pointer movement does not wait for the video stream. Normal exit restores
the desktop pointer. HEVC is not negotiated by this legacy implementation.
Local input wakes USB processing immediately. The isolated FFmpeg demux
library assembles large PES frames with their original timestamps; see
FFMPEG-SOURCE.txt. Parser mode remains available for recovery.
Normal app sessions continue until stopped. Startup waits up to ten minutes.
Some repeat starts require reconnecting the phone USB cable. A persistent
phone-service listener stall once required restarting the phone. This is a
preview, not a completed compatibility claim for every Samsung phone.

Requires the existing DoveOS desktop and DovePlayer runtime/broker package.
No ADB or scrcpy desktop/control transport. No phone firmware changes.
Only this app's helpers are copied into RAM. RAM diagnostic logs are bounded.
''')
(OUT/'NOTICES.txt').write_bytes(b'''DeX (legacy) native interoperability implementation.
Original Samsung client binaries and private captures are not distributed.

UI, input cursor and live frontend derived from DoveOS/DoveDeX/DovePlayer:
GPL-2.0-or-later. Source is in doveos_v2/dex-legacy and the existing
doveos_v2/doveplayer and doveos_v2/dovedex directories in this project.
The shared hardware broker and codec runtime remain in their existing
DovePlayer package with its notices. DeX's isolated FFmpeg demux library is
LGPL-2.1-or-later; see FFMPEG-SOURCE.txt, its patch and source bundle.
This package includes BoringSSL's
libcrypto.so.0, with the accompanying BoringSSL license.
''')
license_dir=HERE.parent/'dovedex/licenses'
names=set(files)|{'README.txt','NOTICES.txt'}
for path in license_dir.iterdir():
    if path.is_file() and ('boring' in path.name.lower() or 'gpl-2' in path.name.lower()):
        (OUT/path.name).write_bytes(path.read_bytes())
        names.add(path.name)
members=[OUT/name for name in sorted(names)]
(OUT/'files.sha256').write_bytes(''.join(hashlib.sha256(p.read_bytes()).hexdigest()+'  '+p.name+'\n' for p in members).encode())
archive=HERE/'artifacts/DeX-Legacy-preview.tar.gz'
with tarfile.open(archive,'w:gz',format=tarfile.GNU_FORMAT) as t:
    for path in members+[OUT/'files.sha256']:
        info=t.gettarinfo(str(path),arcname='DeX-Legacy/'+path.name)
        info.mode=0o755 if path.name in ['transport','player','input','ui'] or path.suffix=='.sh' else 0o644
        info.uid=info.gid=0;info.uname=info.gname='root'
        with path.open('rb') as source:t.addfile(info,source)
print('PACKAGED',len(members),'files',archive.name,'bytes',archive.stat().st_size)
