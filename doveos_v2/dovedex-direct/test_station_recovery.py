"""Exercise recovery decisions against association-only and missing-lease faults.

No network tools or signals run: functions at the OS boundary are substituted.
The production policy, address validation, retry limits and logging run unchanged.
"""
from pathlib import Path
import subprocess,tempfile
HERE=Path(__file__).resolve().parent
CASES={
 'healthy':(0,False,'STATION_NETWORK_RESTORED'),
 'missing_ip':(0,True,'STATION_NETWORK_RESTORED'),
 'missing_route':(0,True,'STATION_NETWORK_RESTORED'),
 'gateway_unreachable':(1,True,'STATION_NETWORK_NOT_RESTORED'),
 'association_failed':(1,False,'STATION_LINK_NOT_RESTORED'),
 'replaced_dhcp_recovers':(0,True,'STATION_DHCP_RENEW_SKIPPED_IDENTITY'),
 'replaced_dhcp_stalls':(1,True,'STATION_NETWORK_NOT_RESTORED'),
 'invalid_address':(1,True,'STATION_NETWORK_NOT_RESTORED'),
 'p2p_default_wins':(1,True,'STATION_NETWORK_NOT_RESTORED'),
}
for case,(rc,renew,marker) in CASES.items():
 with tempfile.TemporaryDirectory(prefix='dovedex-recovery-') as folder:
  script=r'''
STAGE=$1;scenario=$2;clock=0;renewals=0
. "$3/station-recovery.sh"
ipv4(){ printf '%s\n' "$1" | awk -F. 'NF!=4 {exit 1} {for(i=1;i<=4;i++)if($i !~ /^[0-9]+$/ || $i>255)exit 1}'; }
station_state_now(){ if [ "$scenario" = association_failed ];then echo SCANNING;else echo COMPLETED;fi; }
station_carrier_now(){ echo 1; }
station_ipv4_now(){
 case "$scenario" in
  invalid_address)echo 10.0.999.8/24;;
  missing_ip|replaced_dhcp_recovers)[ "$clock" -ge 3 ] && echo 10.0.0.8/24;;
  replaced_dhcp_stalls):;;
  *)echo 10.0.0.8/24;;
 esac
}
station_gateway_now(){ if [ "$scenario" != missing_route ] || [ "$clock" -ge 3 ];then echo 10.0.0.1;fi; }
station_selected_route_now(){
 if [ "$scenario" = p2p_default_wins ];then echo '1.1.1.1 dev p2p0 src 169.254.141.218';
 else echo '1.1.1.1 via 10.0.0.1 dev wlan0 src 10.0.0.8';fi
}
station_ping(){ [ "$scenario" != gateway_unreachable ]; }
station_wait(){ clock=$((clock+1)); }
station_renew_owned(){ renewals=$((renewals+1));case "$scenario" in replaced_dhcp*)return 1;;esac;return 0; }
station_restore_network
rc=$?
printf 'renewals=%s clock=%s\n' "$renewals" "$clock"
cat "$STAGE/events.log"
exit "$rc"
'''
  p=subprocess.run(['sh','-s','--',folder,case,str(HERE)],input=script,text=True,capture_output=True,timeout=4)
  assert p.returncode==rc and marker in p.stdout,(case,p.stdout,p.stderr)
  assert ('renewals=1' if renew else 'renewals=0') in p.stdout,p.stdout
  if rc:assert 'STATION_NETWORK_RESTORED' not in p.stdout,p.stdout
  print('PASS recovery '+case)
# A stale saved PID identity must never receive a renewal signal.
with tempfile.TemporaryDirectory() as folder:
 p=subprocess.run(['sh','-c',r'''
STAGE=$1;. "$2/station-recovery.sh"
printf '%s 0\n' "$$" > "$STAGE/station_dhcp.identity"
station_dhcp_identity(){ echo SHOULD_NOT_REACH;return 0; }
kill(){ echo WRONG_SIGNAL;return 0; }
station_renew_owned
''','test',folder,str(HERE)],capture_output=True,text=True,timeout=4)
 assert p.returncode==1 and not p.stdout,p
 print('PASS recovery stale_pid_no_signal')
print('10 station recovery cases passed')
