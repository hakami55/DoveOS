#!/bin/sh
bridge_signal_child(){
 child=$1;pattern=$2
 [ -r "/proc/$child/cmdline" ] || return 0
 parent=$(awk '/^PPid:/{print $2}' "/proc/$child/status")
 [ "$parent" = "$$" ] || return 1
 cmd=$(tr '\000' ' ' < "/proc/$child/cmdline")
 case "$cmd" in *"$pattern"*)kill -TERM "$child" 2>/dev/null || :;;*)return 1;;esac
}
