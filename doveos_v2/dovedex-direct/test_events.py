"""Actual attached-datagram event delivery, redaction and bounded-child tests."""
import os,socket,subprocess,sys,tempfile,time
from pathlib import Path
binary=sys.argv[1:]
def trial(hang=False,trace=False):
 with tempfile.TemporaryDirectory(prefix='dd-events-') as d:
  root=Path(d);sock=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM)
  sock.bind(str(root/'ctrl'));sock.settimeout(4)
  script=root/'action.sh'
  script.write_text('#!/bin/sh\n'+('sleep 30\n' if hang else 'printf "%s|%s\\n" "$1" "$2" >> "'+str(root/'actions')+'"\n'))
  p=subprocess.Popen(binary+[str(root/'ctrl'),str(script),'2' if hang else '5']+(['trace'] if trace else []),stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
  msg,peer=sock.recvfrom(4096);assert msg==b'ATTACH'
  sock.sendto(b'OK\n',peer)
  if trace:
   msg,levelpeer=sock.recvfrom(4096);assert msg==b'LEVEL 1' and levelpeer==peer
   sock.sendto(b'OK\n',peer)
   sock.sendto(b'<1>P2P: State IDLE -> SEARCH',peer)
   sock.sendto(b'<1>P2P: Scan SSID=PRIVATE psk=SECRET',peer)
  events=[
   b'<3>P2P-DEVICE-FOUND 0a:c5:e1:85:9e:37 name=PRIVATE',
   b'<3>P2P-PROV-DISC-PBC-REQ 0a:c5:e1:85:9e:37 dev_passwd_id=4',
   b'IFNAME=p2p0 <3>P2P-GO-NEG-REQUEST 0a:c5:e1:85:9e:37 go_intent=13',
   b'<3>P2P-GO-NEG-SUCCESS role=client',
   b'<3>P2P-GROUP-STARTED p2p0 client ssid="SECRET" psk=PRIVATE',
   b'<3>P2P-GROUP-REMOVED p2p0 client reason=REQUESTED',
   b'IFNAME=wlan0 <3>P2P-GO-NEG-REQUEST 11:22:33:44:55:66',
   b'<3>P2P-GO-NEG-REQUEST not-a-mac;touch',
   b'<3>P2P-GROUP-STARTED '+b'x'*5000]
  for e in events[:2] if hang else events:sock.sendto(e,peer)
  if hang:
   out,_=p.communicate(timeout=4);assert p.returncode==5,out
  else:
   deadline=time.monotonic()+3
   while time.monotonic()<deadline:
    if (root/'actions').exists() and len((root/'actions').read_text().splitlines())==6:break
    time.sleep(.03)
   p.terminate();out,_=p.communicate(timeout=3)
   lines=(root/'actions').read_text().splitlines()
   assert len(lines)==6,lines
   assert lines[0]=='p2p0|P2P-DEVICE-FOUND 0a:c5:e1:85:9e:37',lines
   lines=lines[1:]
   assert lines[0]=='p2p0|P2P-PROV-DISC-PBC-REQ 0a:c5:e1:85:9e:37',lines
   assert lines[1]=='p2p0|P2P-GO-NEG-REQUEST 0a:c5:e1:85:9e:37',lines
   assert lines[3]=='p2p0|P2P-GROUP-STARTED p2p0 client',lines
   assert 'SECRET' not in ''.join(lines) and 'PRIVATE' not in ''.join(lines)
   assert p.returncode==0,(p.returncode,out)
  assert 'PRIVATE' not in out and 'SECRET' not in out,out
  if trace:assert 'TRACE P2P: State IDLE -> SEARCH' in out,out
  assert not Path(peer).exists(),peer
  sock.close()
  print('PASS', 'bounded_handler' if hang else 'requests_groups_redaction_and_exit')
trial();trial(True);trial(trace=True)
