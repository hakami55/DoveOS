"""Exercise real action/negotiation scripts with inert control and clock hooks."""
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
PEER = '0a:c5:e1:85:9e:37'

def case(kind):
    with tempfile.TemporaryDirectory(prefix='dovedex-negotiation-') as folder:
        p = Path(folder)
        for name in ('action.sh', 'negotiation.sh'):
            shutil.copy2(HERE / name, p / name)
        (p / 'common.sh').write_text('STAGE=' + shlex.quote(folder) + r'''
mono_seconds(){ cat "$STAGE/now"; }
ok(){
 echo "$*" >> "$STAGE/commands"
 ctrl_result=$(cat "$STAGE/reply")
 [ "$ctrl_result" = OK ]
}
''')
        (p / 'expected-peer').write_text(PEER + '\n')
        (p / 'now').write_text('100\n')
        reply = {'ack': 'OK', 'transport': 'Failed to connect to control socket',
                 'channel': 'FAIL-CHANNEL-UNAVAILABLE'}.get(kind, 'FAIL')
        (p / 'reply').write_text(reply + '\n')
        def event(name, peer=''):
            subprocess.run(['sh', str(p / 'action.sh'), 'p2p0', name + (' ' + peer if peer else '')],
                           check=True, capture_output=True, text=True, timeout=2)
        def check():
            return subprocess.run(['sh', '-c', '. "$1/common.sh"; . "$1/negotiation.sh"; negotiation_check',
                                   'test', folder], capture_output=True, text=True, timeout=2).returncode
        event('P2P-PROV-DISC-PBC-REQ', 'aa:bb:cc:dd:ee:ff' if kind == 'foreign' else PEER)
        if kind == 'foreign':
            assert not (p / 'commands').exists() and not (p / 'connect-pending').exists()
        elif kind in ('transport', 'channel'):
            assert (p / 'stop').exists() and not (p / 'connect-pending').exists()
        elif kind == 'ack':
            assert check() == 0 and not (p / 'connect-pending').exists()
        else:
            assert check() == 0 and not (p / 'stop').exists()
            event('P2P-GO-NEG-REQUEST', PEER)
            assert len((p / 'commands').read_text().splitlines()) == 1
            if kind == 'success':
                event('P2P-GO-NEG-SUCCESS')
                (p / 'now').write_text('121\n')
                assert check() == 0 and (p / 'negotiated').exists()
                assert not (p / 'connect-pending').exists()
            elif kind == 'failure_event':
                event('P2P-GO-NEG-FAILURE')
                assert check() != 0 and (p / 'stop').exists()
            elif kind == 'bad_clock':
                (p / 'now').write_text('broken\n')
                assert check() != 0 and (p / 'stop').exists()
            else:
                (p / 'now').write_text('119\n'); assert check() == 0
                (p / 'now').write_text('120\n'); assert check() != 0
                event('P2P-GO-NEG-SUCCESS')
                assert not (p / 'negotiated').exists() and (p / 'stop').exists()
        print('PASS negotiation ' + kind)

for k in ('success', 'expiry', 'ack', 'transport', 'channel', 'failure_event', 'bad_clock', 'foreign'):
    case(k)

def preauth(kind):
    """Pre-authorization on DEVICE-FOUND (live 7 Nov 2026 race fix)."""
    with tempfile.TemporaryDirectory(prefix='dovedex-preauth-') as folder:
        p = Path(folder)
        for name in ('action.sh', 'negotiation.sh'):
            shutil.copy2(HERE / name, p / name)
        (p / 'common.sh').write_text('STAGE=' + shlex.quote(folder) + r'''
mono_seconds(){ cat "$STAGE/now"; }
ok(){
 echo "$*" >> "$STAGE/commands"
 ctrl_result=$(cat "$STAGE/reply")
 [ "$ctrl_result" = OK ]
}
''')
        (p / 'expected-peer').write_text(PEER + '\n')
        (p / 'now').write_text('100\n')
        (p / 'reply').write_text(('FAIL' if kind == 'auth_fails' else 'OK') + '\n')
        def event(name, peer=''):
            subprocess.run(['sh', str(p / 'action.sh'), 'p2p0', name + (' ' + peer if peer else '')],
                           check=True, capture_output=True, text=True, timeout=5)
        commands = lambda: (p / 'commands').read_text().splitlines() if (p / 'commands').exists() else []
        log = lambda: (p / 'events.log').read_text() if (p / 'events.log').exists() else ''
        event('P2P-DEVICE-FOUND', 'aa:bb:cc:dd:ee:ff' if kind == 'foreign_found' else PEER)
        if kind == 'foreign_found':
            assert commands() == [] and not (p / 'auth-once').exists()
            print('PASS preauth ' + kind); return
        assert commands() == ['p2p_connect %s pbc auth go_intent=0' % PEER], commands()
        if kind == 'auth_fails':
            assert 'P2P_PREAUTHORIZE_FAILED' in log() and not (p / 'auth-once').exists()
            (p / 'reply').write_text('OK\n')
            event('P2P-PROV-DISC-PBC-REQ', PEER)   # falls back to the original path
            assert commands()[-1] == 'p2p_connect %s pbc go_intent=0' % PEER and len(commands()) == 2
        else:
            assert (p / 'peer-authorized').exists() and 'P2P_PEER_PREAUTHORIZED' in log()
            event('P2P-DEVICE-FOUND', PEER)        # repeated sightings: still one authorization
            event('P2P-PROV-DISC-PBC-REQ', PEER)
            event('P2P-GO-NEG-REQUEST', PEER)
            assert len(commands()) == 1, commands()
            assert log().count('P2P_REQUEST_PREAUTHORIZED') == 1 and not (p / 'connect-once').exists()
        print('PASS preauth ' + kind)

for k in ('authorized', 'auth_fails', 'foreign_found'):
    preauth(k)
