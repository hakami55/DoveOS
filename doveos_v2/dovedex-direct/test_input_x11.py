"""Run the ARM Xlib input helper under qemu against WSL Xvfb with XTest events.
Asserts the exact KMS-style records it forwards (offline; no dock or phone).
Needs Xvfb, qemu-arm, the desktop runtime libraries and artifacts/test-input-inject."""
import os,socket,struct,subprocess,sys,time,uuid
from pathlib import Path
HERE=Path(__file__).resolve().parent
LIB=os.environ.get('DOVEOS_DESKTOP_ROOT','/opt/doveos-desktop-root')  # extracted doveos-v2.ext2
stage=Path('/tmp/dovedex-direct-trial-'+uuid.uuid4().hex[:12]);stage.mkdir(mode=0o700)
marker=Path('/tmp/doveos-direct-display');own_marker=not marker.exists()
if own_marker:marker.write_text('test\n')
sock=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM);sock.bind(str(stage/'input.sock'));sock.settimeout(0.3)
x=subprocess.Popen(['Xvfb',':58','-screen','0','1280x720x24','-nolisten','tcp'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
try:
 time.sleep(1.5);env=dict(os.environ,DISPLAY=':58')
 p=subprocess.Popen(['qemu-arm','-L',LIB,'-E','LD_LIBRARY_PATH=%s/usr/lib/arm-linux-gnueabihf:%s/lib/arm-linux-gnueabihf'%(LIB,LIB),
                     str(HERE/'artifacts/input-armhf'),str(stage)],env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
 time.sleep(3)
 subprocess.run([str(HERE/'artifacts/test-input-inject')],env=env,check=True,timeout=20)
 out=p.communicate(timeout=15)[0]
 recs=[]
 while True:
  try:b=sock.recv(64)
  except socket.timeout:break
  assert b[:4]==b'DXI1';recs.append(b[12:])
 mouse=[(r[5],struct.unpack('>II',r[6:14])) for r in recs if len(r)==14]
 keys=[(r[7]|r[8]<<8,r[5]) for r in recs if len(r)==11]
 assert 'DOVEDEX_INPUT_READY screen=1280x720' in out and 'quit=1' in out,out
 assert (stage/'stop').exists(),'Ctrl+Alt+Shift+Q must request stop'
 assert mouse[0]==(0,(960,540)),mouse
 events=[e for e,_ in mouse]
 assert events.index(2)<events.index(1)<events.index(4)<events.index(3)<events.index(7),events  # left, right, wheel
 assert (30,0) in keys and (30,1) in keys and (103,0) in keys and (103,1) in keys,keys   # down=0, up=1
 assert keys.index((30,0))<keys.index((30,1)),keys
 # Modifiers before Q are forwarded; Q itself (16) is consumed by the shortcut.
 assert (16,0) not in keys,keys
 # Release-all on exit: every pressed key has a matching release.
 for c,_ in keys:assert (c,0) not in keys or (c,1) in keys,(c,keys)
 print('PASS xlib input',len(mouse),'mouse',len(keys),'key records')
finally:
 x.terminate();x.wait()
 if own_marker:marker.unlink(missing_ok=True)
 for f in stage.iterdir():f.unlink()
 stage.rmdir()
