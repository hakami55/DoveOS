"""Add the wireless launcher to an exact accepted USB package, preserving its backend."""
from pathlib import Path
import argparse
import hashlib
import json
import shutil
import tarfile

HERE = Path(__file__).resolve().parent
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--base-package', type=Path, required=True)
p.add_argument('--ui', type=Path, required=True)
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
baseline = a.base_package.resolve()
out = a.output.resolve()
assert not out.exists(), 'Use a new output directory.'
expected = {}
for line in (baseline/'files.sha256').read_text().splitlines():
    digest, name = line.split(None, 1)
    name = name.strip()
    assert Path(name).name == name and name not in expected
    assert hashlib.sha256((baseline/name).read_bytes()).hexdigest() == digest, name
    expected[name] = digest
assert expected['transport'] == 'e9946a7346de1129c3876c47e2c5597a2a16c6baec34f90acc93f5cbc6b75342'
assert expected['input'] == '93b998c09aad2f035ed24b5d4fa7c56f6e16d2227c15d738ffbdbfc7a7315a3e'
assert expected['ui'] == '0a96652730c40728a5adbde3d62558ec9c20d0774dcb27bd17417ca2c61cc7f9'
ui = a.ui.read_bytes()
assert ui[:4] == b'\x7fELF'
out.mkdir(parents=True)
for name in expected:
    shutil.copy2(baseline/name, out/name)
(out/'ui').write_bytes(ui)
(out/'wireless-request.sh').write_bytes((HERE/'wireless-request.sh').read_bytes().replace(b'\r\n', b'\n'))
readme = (out/'README.txt').read_text()
old = '''2026-10-31 revised input candidate: right-click uses Samsung's contact order
(id 1 then id 0). Keep both right-click contacts during movement;
recover missed physical button releases and release held gestures on channel
reconnect. The first candidate failed physical testing; the corrected contact
order passes offline checks and still requires physical acceptance.'''
assert old in readme
readme = readme.replace(old, '''The corrected USB right-click contact order was physically accepted on the
owner's Android device. This launcher update preserves that accepted USB input and
transport, along with the accepted player, libraries and live.sh.''')
readme += '''

Wireless DeX preview (31 October 2026)
Choose Start USB DeX for the original Samsung DeX for PC USB path.
Choose Start Wireless DeX for the phone's DeX on TV or monitor path.
Wireless uses the existing boot-initialized HP Miracast receiver and H.264
hardware video/audio. It does not use USB DeX over a TCP tunnel, ADB or scrcpy.
Save DoveOS work before Wireless: desktop apps close during the handoff.
Disconnect phone USB from the dock. On the phone choose DeX on TV or monitor,
select HP Lap Dock and accept. Ctrl+Alt+Shift+Q returns to DoveOS.
No shared router or saved Wi-Fi password is required for this Wi-Fi Direct link.

The owner's Android 10 / One UI 2.x Android device has accepted native wireless picture,
keyboard/touchpad input, sound and clean return/reconnect. Initial stutter was
reported to settle. Earlier low audio is no longer present in the latest owner
check after recovery; its exact cause is unconfirmed. No universal audio fix
or other-phone compatibility is claimed. USB One UI version limits above do
not establish Wireless DeX support: the phone must offer DeX on TV or monitor.
The launcher itself needs its own physical acceptance after installation.

Requires this dock's qualified receiver/input builds and corrected startup order.
If preflight reports incomplete receiver startup, leave the desktop running and
use the established clean-restart procedure; do not repeatedly restart services.
No new kernel, firmware, receiver executable or internal startup change is made
by this package. Display output remains 720p. Sealed private captures and phone
pairing state are excluded.
'''
(out/'README.txt').write_text(readme, encoding='utf-8', newline='\n')
names = sorted(set(expected)|{'wireless-request.sh'})
sums = {name: hashlib.sha256((out/name).read_bytes()).hexdigest() for name in names}
for name, digest in expected.items():
    if name not in {'ui', 'README.txt'}:
        assert sums[name] == digest, 'USB file changed: '+name
(out/'files.sha256').write_bytes(''.join(f'{sums[name]}  {name}\n' for name in names).encode('ascii'))
archive = out.parent/(out.name+'.tar.gz')
assert not archive.exists()
with tarfile.open(archive, 'w:gz', format=tarfile.GNU_FORMAT) as t:
    for name in names+['files.sha256']:
        path = out/name
        info = t.gettarinfo(str(path), arcname='DeX-Legacy/'+name)
        info.mode = 0o755 if name in {'transport','player','input','ui'} or name.endswith('.sh') else 0o644
        info.uid = info.gid = 0
        info.uname = info.gname = 'root'
        with path.open('rb') as f:
            t.addfile(info, f)
receipt = {'base_package':str(baseline), 'package':str(out), 'archive':str(archive),
           'changed_files':['README.txt','ui'], 'added_files':['wireless-request.sh'],
           'usb_backend_unchanged':True, 'hashes':sums}
out.with_suffix('.receipt.json').write_text(json.dumps(receipt,indent=2)+'\n', encoding='utf-8')
print(json.dumps({k:v for k,v in receipt.items() if k != 'hashes'}, indent=2))
