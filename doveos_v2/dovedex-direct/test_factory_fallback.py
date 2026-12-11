"""Exercise real recovery policy with inert device boundaries; never touches a dock."""
from pathlib import Path
import subprocess,tempfile
HERE=Path(__file__).resolve().parent
CASES=('clean','fallback','busy_then_fallback','unknown_ip','active_group',
       'wrong_owner','wrong_hash','different_route','missing_failure',
       'busy_timeout','second_mutation','mutation_command_fails',
       'station_flap','station_timeout','station_flap_after_repair',
       'empty_original_hp_idle','empty_original_unknown')
script=r'''
STAGE=$1;scenario=$2;clock=0;repaired=0
. "$3/post-restore.sh"
case "$scenario" in empty_*) : > "$STAGE/original-p2p-cidr";; *) printf '192.168.49.200/24' > "$STAGE/original-p2p-cidr";; esac
: > "$STAGE/station-was-connected"
post_restore_identity(){ [ "$scenario" != wrong_owner ]; }
post_restore_stock_hash(){
 if [ "$scenario" = wrong_hash ];then echo wrong;
 else echo 3e58cec00d65dc7e54201d17651884b6d4b1cf7f3e821bc9050bd2d7ec0f86fe;fi
}
post_restore_carrier(){ if [ "$scenario" = active_group ];then echo 1;else echo 0;fi; }
post_restore_p2p_state(){ echo SCANNING; }
post_restore_cidr(){
 # Live 7 Nov: empty at takeover, HP's idle address after resume.
 if [ "$scenario" = empty_original_hp_idle ];then echo 192.168.49.200/24;
 elif [ "$scenario" = empty_original_unknown ];then echo 10.9.8.7/24;
 elif [ "$scenario" = clean ] || [ "$scenario" = station_flap ] || [ "$scenario" = station_timeout ] || [ "$clock" -lt 2 ];then echo 192.168.49.200/24;
 elif [ "$scenario" = unknown_ip ];then echo 10.9.8.7/24;
 elif [ "$repaired" = 1 ] && { [ "$scenario" != second_mutation ] || [ "$clock" -lt 6 ]; };then echo 192.168.49.200/24;
 else echo 169.254.141.218/16;fi
}
post_restore_routes(){
 if [ "$scenario" = different_route ];then echo 'default via 169.254.1.1 dev p2p0';
 else echo 'default dev p2p0';fi
}
post_restore_stock_busy(){
 [ "$scenario" = busy_timeout ] || { [ "$scenario" = busy_then_fallback ] && [ "$clock" -lt 7 ]; }
}
post_restore_dhcp_failed(){ [ "$scenario" != missing_failure ]; }
station_network_ready(){
 [ "$(post_restore_cidr)" = 192.168.49.200/24 ] || return 1
 [ "$scenario" != station_timeout ] || return 1
 if [ "$scenario" = station_flap ] || [ "$scenario" = station_flap_after_repair ];then
  [ "$clock" != 4 ] || return 1
 fi
 return 0
}
post_restore_wait(){ clock=$((clock+1)); }
ip(){
 echo "$*" >> "$STAGE/mutations"
 [ "$scenario" != mutation_command_fails ] || return 1
 [ "$*" != 'addr add 192.168.49.200/24 brd 192.168.49.255 dev p2p0' ] || repaired=1
 return 0
}
post_restore_settled;rc=$?
echo clock=$clock
cat "$STAGE/events.log"
exit "$rc"
'''
for case in CASES:
    with tempfile.TemporaryDirectory() as folder:
        p=Path(folder)
        r=subprocess.run(['sh','-s','--',folder,case,str(HERE)],input=script,text=True,capture_output=True,timeout=4)
        passed=case in ('clean','fallback','busy_then_fallback','station_flap','station_flap_after_repair','empty_original_hp_idle')
        assert (r.returncode==0)==passed,(case,r.stdout,r.stderr)
        mutations=(p/'mutations').read_text().splitlines() if (p/'mutations').exists() else []
        if case in ('fallback','busy_then_fallback','second_mutation','station_flap_after_repair'):
            assert mutations==['route del default dev p2p0','addr del 169.254.141.218/16 dev p2p0','addr add 192.168.49.200/24 brd 192.168.49.255 dev p2p0'],(case,mutations)
        elif case=='mutation_command_fails': assert len(mutations)==1
        else: assert not mutations,(case,mutations)
        if passed: assert 'RESTORE_NETWORK_SETTLED_45S' in r.stdout
        else: assert 'RESTORE_NETWORK_SETTLED_45S' not in r.stdout
        if case in ('station_flap','station_flap_after_repair'):
            assert 'RESTORE_STATION_RECHECK' in r.stdout and 'clock=14' in r.stdout,r.stdout
            assert 'RESTORE_NETWORK_CHANGED_AFTER_RESUME' not in r.stdout,r.stdout
        if case=='station_timeout':assert 'clock=22' in r.stdout and 'RESTORE_NETWORK_SETTLE_TIMEOUT' in r.stdout,r.stdout
        print('PASS factory fallback '+case)
print(str(len(CASES))+' bounded network-settlement cases passed')
