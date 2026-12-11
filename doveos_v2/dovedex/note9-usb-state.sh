#!/bin/sh
# Parse current fields only. dumpsys also embeds stale historical ENABLED logs.
bridge_display_id(){
 awk '
 /^ *mDesktopDisplayId=[0-9]+ *$/ {n++; id=$0;sub(/^ *mDesktopDisplayId=/,"",id);sub(/ *$/,"",id)}
 /^ *mState=State/ {states++;if(index($0,"SemDesktopModeState(ENABLED, STATE_UNDEFINED, DISPLAY_TYPE_DUAL)"))enabled++}
 END {if(n==1 && states==1 && enabled==1 && id+0>0){print id;exit 0}exit 1}'
}
