"""Synthetic RTP -> real ARM demux client -> mock decoder IPC, not GPU evidence."""
from pathlib import Path
import array,os,socket,struct,subprocess,tempfile,threading,time,sys,datetime
from test_receiver import Peer,message
HERE=Path(__file__).resolve().parent
LIB=os.environ.get('DOVEOS_MPV_LIB','/opt/doveos-mpv/lib')+':/opt/lapdock-focal-cross/lib/arm-linux-gnueabihf:/opt/lapdock-focal-cross/usr/lib/arm-linux-gnueabihf'
CMD=['qemu-arm','-L','/opt/lapdock-focal-cross','-E','LD_LIBRARY_PATH='+LIB,str(HERE/'artifacts/playback-armhf')]
MSG=struct.Struct('<6Iq');MAGIC=0x44564c43
def exact(s,n):
 b=b''
 while len(b)<n:
  x=s.recv(n-len(b))
  if not x:raise EOFError()
  b+=x
 return b
def test(kind):
 private_audio = kind in ('private_audio','slow_start')
 stream_seconds = 16 if private_audio else 7
 # mkdtemp may add '_', which the player correctly rejects in stage names.
 import uuid;stage=Path('/tmp/dovedex-direct-trial-'+uuid.uuid4().hex[:12]);stage.mkdir(mode=0o700)
 # Shared socket name belongs only to this isolated WSL test process.
 q=Path('/tmp/doveplayer');q.mkdir(exist_ok=True);path=q/'video.sock'
 assert not path.exists(),'another player owns WSL socket'
 errors=[];counts={'packets':0,'display':0,'release':0};stop=threading.Event()
 listener=socket.socket(socket.AF_UNIX);listener.bind(str(path));listener.listen();listener.settimeout(15)
 def broker():
  try:
   with listener.accept()[0] as c:
    c.settimeout(12);m=MSG.unpack(exact(c,MSG.size));assert m[0:3]==(MAGIC,1,0) and m[3:5]==(1280,720),m
    if kind=='slow_start':time.sleep(3)  # bounded display release/OMX initialization
    a,b=socket.socketpair();a.settimeout(10)
    with a,b:
     c.sendmsg([MSG.pack(MAGIC,4,0,0,0,0,0)],[(socket.SOL_SOCKET,socket.SCM_RIGHTS,array.array('i',[b.fileno()]))])
     fd=os.open('/dev/null',os.O_RDONLY)
     try:
      while not stop.is_set():
       try:m=MSG.unpack(exact(c,MSG.size))
       except EOFError:break
       if m[1]==3:break
       assert m[1]==2 and 0<m[2]<=5*1024*1024,m
       payload=exact(c,m[2]);assert payload.startswith((b'\x00\x00\x00\x01',b'\x00\x00\x01'))
       counts['packets']+=1
       if kind=='slow_start' and counts['packets']==1:time.sleep(1)  # initial decoded output
       if kind=='broker_disconnect' and counts['packets']==3:break
       token=counts['packets']
       c.sendmsg([MSG.pack(MAGIC,9,1,1280,720,token,m[6])+struct.pack('<III',0,1280,1280*720)],[(socket.SOL_SOCKET,socket.SCM_RIGHTS,array.array('i',[fd]))])
       while True:
        try:ctl=MSG.unpack(exact(a,MSG.size))
        except EOFError:return
        assert ctl[0]==MAGIC and ctl[5]==token,ctl
        if ctl[1]==7:counts['display']+=1
        elif ctl[1]==8:counts['release']+=1;break
        else:raise AssertionError(ctl)
     finally:os.close(fd)
  except Exception as e:
   if not stop.is_set():errors.append(repr(e))
 t=threading.Thread(target=broker,daemon=True);t.start()
 aac=kind=='aac_session';audio={'bytes':0,'ops':[]}
 apath=q/'audio.sock';alisten=None
 if aac:
  assert not apath.exists(),'another audio service owns WSL socket'
  alisten=socket.socket(socket.AF_UNIX);alisten.bind(str(apath));alisten.listen();alisten.settimeout(15)
  DA=struct.Struct('<IIIiq')
  def audio_service():
   try:
    with alisten.accept()[0] as c:
     c.settimeout(12)
     while not stop.is_set():
      try:m=DA.unpack(exact(c,DA.size))
      except (EOFError,OSError):break
      assert m[0]==0x44415031 and 1<=m[1]<=6 and m[2]<=32768,m
      if m[2]:exact(c,m[2])
      if m[1]==2:audio['bytes']+=m[2]
      audio['ops'].append(m[1]);c.sendall(DA.pack(m[0],m[1],m[2],0,0))
   except Exception as e:
    if not stop.is_set():errors.append('audio '+repr(e))
  threading.Thread(target=audio_service,daemon=True).start()
 player=receiver=sender=None
 try:
  fixture=HERE/'artifacts/synthetic-720p.ts'
  if aac:
   fixture=HERE/'artifacts/synthetic-720p-aac.ts'
   if not fixture.exists():
    subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-f','lavfi','-i','testsrc2=size=1280x720:rate=30','-f','lavfi','-i','sine=frequency=440:sample_rate=48000','-t','7','-c:v','libx264','-preset','ultrafast','-tune','zerolatency','-x264-params','keyint=30:scenecut=0:repeat-headers=1','-c:a','aac','-ar','48000','-ac','2','-b:a','128k','-f','mpegts',str(fixture)],check=True,timeout=45)
  elif private_audio:
   from make_wfd_fixture import make
   fixture=make(HERE/'artifacts')
  elif not fixture.exists():
   subprocess.run(['ffmpeg','-hide_banner','-loglevel','error','-f','lavfi','-i','testsrc2=size=1280x720:rate=30','-t','7','-c:v','libx264','-preset','ultrafast','-tune','zerolatency','-x264-params','keyint=30:scenecut=0:repeat-headers=1','-an','-f','mpegts',str(fixture)],check=True,timeout=25)
  args=['0',str(stage),'audio'] if aac else ['10' if private_audio else '5',str(stage)]
  player=subprocess.Popen(CMD+args,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
  # Wait for the actual FFmpeg UDP listener, without consuming its packets.
  end=time.monotonic()+6
  while time.monotonic()<end:
   if ':47EA ' in Path('/proc/net/udp').read_text():break  #18410
   assert player.poll() is None,'player failed before UDP bind';time.sleep(.05)
  else:raise AssertionError('player UDP listener missing')
  with socket.socket() as srv:
   srv.bind(('127.0.0.2',0));srv.listen();srv.settimeout(5);port=srv.getsockname()[1]
   receiver=subprocess.Popen([str(HERE/'artifacts/receiver-host'),'127.0.0.1','127.0.0.2','22' if private_audio else '12',str(port),'18410'],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
   with srv.accept()[0] as c:
    c.settimeout(5);peer=Peer(c)
    peer.send(message('OPTIONS * RTSP/1.0',1));assert peer.read()[0]=='RTSP/1.0 200 OK'
    _,h,_=peer.read();peer.send(message('RTSP/1.0 200 OK',h['CSeq']))
    peer.send(message('GET_PARAMETER * RTSP/1.0',2,'wfd_video_formats\r\n'))
    assert b'00000020' in peer.read()[2]
    peer.send(message('SET_PARAMETER * RTSP/1.0',3,'wfd_presentation_URL: rtsp://127.0.0.2/wfd1.0/streamid=0 none\r\nwfd_trigger_method: SETUP\r\n'))
    peer.read();_,h,_=peer.read();peer.send(message('RTSP/1.0 200 OK',h['CSeq'],headers='Session: test\r\n'))
    _,h,_=peer.read();peer.send(message('RTSP/1.0 200 OK',h['CSeq']))
    data=fixture.read_bytes();assert len(data)%188==0
    def send_fixture():
     with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as u:
      u.bind(('127.0.0.2',0));start=time.monotonic()
      for offset in range(0,len(data),1316):
       if stop.is_set():break
       payload=data[offset:offset+1316];seq=offset//1316
       u.sendto(struct.pack('!BBHII',0x80,33,seq%65536,seq*3000,1)+payload,('127.0.0.1',19000))
       delay=start+stream_seconds*offset/len(data)-time.monotonic()
       if delay>0:time.sleep(delay)
    sender=threading.Thread(target=send_fixture,daemon=True);sender.start()
    if kind=='stop':
     end=time.monotonic()+12
     while counts['display']<3 and time.monotonic()<end and player.poll() is None:time.sleep(.05)
     assert counts['display']>=3,(counts,errors)
     (stage/'stop').touch()
    if aac:
     # Unlimited session: runs past the 7 s fixture until the local stop file.
     end=time.monotonic()+20
     while (counts['display']<60 or audio['bytes']<48000*4) and time.monotonic()<end and player.poll() is None:time.sleep(.05)
     assert counts['display']>=60 and audio['bytes']>=48000*4,(counts,audio['bytes'],errors)
     (stage/'stop').touch()
    out=player.communicate(timeout=25 if private_audio else 18)[0].decode(errors='replace')
    stop.set();sender.join(2)
    receiver.terminate();rout=receiver.communicate(timeout=4)[0].decode()
    tag=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%S%fZ')
    (HERE/'artifacts'/('playback-'+kind+'-'+tag+'.log')).write_text(out+'\n'+rout)
    assert not errors,errors
    if kind=='broker_disconnect':assert player.returncode==1 and 'failed=1' in out,out
    else:assert player.returncode==0 and counts['display']>=3 and 'failed=0' in out,out
    if private_audio:
     assert counts['display']>=280 and 'Circular buffer overrun' not in out,(counts,out)
    if aac:
     assert 'PLAYER_MODE seconds=0 audio=1' in out and 'audio_blocks=0 ' not in out and audio['ops'][0]==1,(out,audio['ops'][:3])
    assert 'RTP_MPEGTS_CONFIRMED' in rout and 'FORWARD_RESULT packets=0' not in rout,rout
    print('PASS playback '+kind+' '+str(counts))
 finally:
  stop.set()
  if sender:sender.join(2)
  for p in (receiver,player):
   if p and p.poll() is None:p.terminate()
   if p:
    try:p.wait(timeout=5)
    except subprocess.TimeoutExpired:p.kill();p.wait()
  listener.close();t.join(1);path.unlink(missing_ok=True)
  if alisten:alisten.close();apath.unlink(missing_ok=True)
  # Only our private files; no shared runtime tree is removed.
  for p in stage.iterdir():p.unlink()
  stage.rmdir()
if __name__ == '__main__':
 for kind in (sys.argv[1:] or ('stop','broker_disconnect','expiry')):test(kind)
