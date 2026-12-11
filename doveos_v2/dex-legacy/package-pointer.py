"""Add Advanced mouse timing to an exact installed Wireless DeX package."""
import argparse
import hashlib
from pathlib import Path
import shutil

HERE = Path(__file__).resolve().parent
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--base-package', type=Path, required=True)
p.add_argument('--ui', type=Path, required=True)
p.add_argument('--input-8ms', type=Path, required=True)
p.add_argument('--output', type=Path, required=True)
a = p.parse_args()
assert not a.output.exists(), 'Use a unique output directory.'
digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
original = {}
for line in (a.base_package/'files.sha256').read_text().splitlines():
    expected, name = line.split(None, 1)
    assert Path(name).name == name and name not in original
    assert digest(a.base_package/name) == expected, name
    original[name] = expected
assert 'wireless-request.sh' in original, 'Start from the accepted wireless package.'
assert digest(a.input_8ms) == 'fde282e7ead63b3145ae64a4f0e3f63637c7885b06052ba5861ca93a932ae0ca'
a.output.mkdir(parents=True)
for name in original:
    shutil.copy2(a.base_package/name, a.output/name)
for name, source in {'ui':a.ui, 'wireless-input-8ms':a.input_8ms,
                     'wireless-request.sh':HERE/'wireless-request.sh',
                     'wireless-pointer.sh':HERE/'wireless-pointer.sh'}.items():
    shutil.copy2(source, a.output/name)
with (a.output/'README.txt').open('a', encoding='utf-8', newline='\n') as f:
    f.write('''\nAdvanced mouse updates (7 November 2026)\n
Open Advanced in DeX (legacy). Standard (16 ms) is the default; Fast (8 ms)
sends mouse movement updates more often. Save, then start Wireless DeX.
This changes the update interval, not pointer travel distance or USB DeX.
The 8 ms helper completed two one-minute trials; visible latency improvement
is not confirmed. The selection persists in home/legacy-wireless-pointer-ms.
Missing or invalid values use 16 ms. A damaged selected helper blocks startup.
Sources: dex_input_matched_8ms.c and build-wireless-pointer.sh in dex-legacy.
The native dex-v2-host.sh must be installed with this package version.
''')
for name, expected in original.items():
    if name not in {'ui','wireless-request.sh','README.txt'}:
        assert digest(a.output/name) == expected, 'Unrelated file changed: '+name
names = sorted(set(original)|{'wireless-pointer.sh','wireless-input-8ms'})
(a.output/'files.sha256').write_text(''.join(digest(a.output/name)+'  '+name+'\n' for name in names), encoding='ascii', newline='\n')
print('PACKAGED',len(names),'files; USB backend preserved')
