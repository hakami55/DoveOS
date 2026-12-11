"""Run actual cleanup scripts in a temporary filesystem with inert OS hooks."""
from pathlib import Path
import os,shlex,subprocess,tempfile
HERE=Path(__file__).resolve().parent
def case(kind):
 with tempfile.TemporaryDirectory(prefix='dovedex-cleanup-') as folder:
  p=Path(folder);q=p/'doveplayer';q.mkdir();(q/'playing').mkdir()
  owner=p/'dovedex-direct-owner';owner.mkdir();(owner/'stage').write_text(folder+'\n')
  (p/'common.sh').write_text('STAGE='+shlex.quote(folder)+r'''
signal_saved(){ echo "SIGNAL $1 $2" >> "$STAGE/signals"; }
sleep(){ :; }
ip(){ echo "IP $*" >> "$STAGE/signals"; }
ok(){ return 0; }
bounded_run(){ shift; echo "BOUNDED $*" >> "$STAGE/signals"; }
ctrl(){ case "$*" in 'get device_name')echo original;;'wfd_subelem_get 0')echo 0006;;'get p2p_disabled')echo 1;;esac; }
''')
  # Rewrite fixed device filesystem paths into this private test directory.
  for name in ('restore.sh','playback.sh'):
   s=(HERE/name).read_text().replace('/tmp/doveplayer',str(q)).replace('/tmp/doveos-direct-display',str(p/'display')).replace('/tmp/dovedex-direct-owner',str(owner))
   (p/name).write_text(s)
  network_rc='1' if kind=='network_failure' else '0'
  (p/'station-recovery.sh').write_text('station_network_ready(){ return '+network_rc+'; }\nstation_restore_network(){ return '+network_rc+'; }\n')
  (p/'post-restore.sh').write_text((HERE/'post-restore.sh').read_text()+r'''
post_restore_cidr(){
 if [ "${pr_count:-0}" -ge 6 ] && [ -f "$STAGE/late-network-fault" ];then echo 169.254.141.218/16;
 else echo 192.168.49.200/24;fi
}
post_restore_carrier(){ echo 0; }
post_restore_wait(){ :; }
post_restore_identity(){ return 1; }
''')
  if kind=='late_network_change':(p/'late-network-fault').touch()
  for name,val in [('original-name','original'),('original-wfd','0006'),('original-disabled','1')]:
   (p/name).write_text(val)
  if kind=='already_connected':
   (p/'station-quiet').touch()
   tick=Path('/proc/self/stat').read_text().split()[21]
   (p/'station.identity').write_text(str(os.getpid())+' '+tick+'\n')
  (p/'radio-owned').touch();(p/'station-was-connected').touch();(p/'playback-owned').touch()
  (p/'original-p2p-cidr').write_text('192.168.49.200/24')
  log='DOVEPLAYER_TEARDOWN_COMPLETE\nSHARED_SESSION_REAPED status=0\n'
  if kind=='vendor_prefix':log='\x1b[0;35m In decoder_deinit:732 set rtk.omx.running to 0\x1b[m'+log
  if kind=='retained_child':(q/'broker-child.pid').write_text('123\n')
  if kind=='retained_display':(p/'display').write_text('123\n')
  if kind=='crashed_broker':log='SHARED_SESSION_REAPED status=139\n'
  if kind=='session_clean':
   (p/'audio.identity').write_text('999999 1\n');(p/'ext-listen-cleared').touch()
   (p/'lps-active').touch();(p/'lps-original').write_text('2\n')
  (p/'broker.log').write_text(log)
  r=subprocess.run(['sh',str(p/'restore.sh')],capture_output=True,text=True,timeout=3)
  events=(p/'events.log').read_text();signals=(p/'signals').read_text()
  if kind=='session_clean':
   assert signals.index('SIGNAL input TERM')<signals.index('SIGNAL receiver TERM'),signals
   assert 'BOUNDED /usr/bin/iwpriv p2p0 pm_set lps=2' in signals and 'RADIO_LPS_RESTORED mode=2' in events,(signals,events)
   assert not (p/'lps-active').exists()
   assert 'SIGNAL audio TERM' in signals and 'SIGNAL audio KILL' in signals and 'P2P_EXT_LISTEN_LEFT_CLEARED' in events,(signals,events)
  if kind in ('clean','session_clean','vendor_prefix','already_connected'):
   assert r.returncode==0 and 'RESTORE_VERIFIED' in events and 'SIGNAL hp CONT' in signals
   if kind=='already_connected':assert 'STATION_ALREADY_READY' in events,events
   assert not owner.exists() and not (q/'playing').exists()
  else:
   assert r.returncode!=0 and 'RESTORE_VERIFIED' not in events and owner.exists(),(kind,events,r.stderr)
   if kind not in ('network_failure','late_network_change'):assert 'SIGNAL hp CONT' not in signals and 'SIGNAL broker TERM' not in signals,signals
   if kind=='late_network_change':assert 'RESTORE_NETWORK_CHANGED_AFTER_RESUME' in events,events
  assert 'SIGNAL broker KILL' not in signals,signals
  assert 'IP addr add 192.168.49.200/24 brd 192.168.49.255 dev p2p0' in signals,signals
  print('PASS cleanup '+kind)
for k in ('clean','session_clean','vendor_prefix','already_connected','retained_child','retained_display','crashed_broker','network_failure','late_network_change'):case(k)
