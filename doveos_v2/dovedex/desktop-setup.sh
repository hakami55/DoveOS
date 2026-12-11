#!/bin/sh
# Sourced by backend.sh after USB/Wi-Fi authorization. Desktop-only routing.
# Phone developer settings are saved before changes and can be restored.

desktop_existing_samsung(){
 desktop_dump=$(adb -s "$serial" shell dumpsys desktopmode 2>/dev/null) || return 1
 desktop_dump=$(printf '%s' "$desktop_dump" | tr -d '\r')
 dex_display=$(printf '%s\n' "$desktop_dump" | sed -n 's/^ *mDesktopDisplayId=\([0-9][0-9]*\) *$/\1/p')
 case "$dex_display" in ''|0|*[!0-9]*) return 1;;esac
 printf '%s\n' "$desktop_dump" | grep '^ *mState=.*SemDesktopModeState(ENABLED, STATE_UNDEFINED, DISPLAY_TYPE_DUAL)' >/dev/null
}

desktop_generic_capabilities(){
 secondary=$(adb -s "$serial" shell pm has-feature android.software.activities_on_secondary_displays 2>/dev/null | tr -d '\r')
 [ "$secondary" = true ] || {
  echo 'This phone does not report secondary-display support. A separate desktop cannot be prepared with this method.';return 4;
 }
 launcher_raw=$(adb -s "$serial" shell cmd package resolve-activity --brief --user current -a android.intent.action.MAIN -c android.intent.category.SECONDARY_HOME 2>/dev/null) || {
  echo 'Could not check the secondary desktop launcher. Unlock the phone and retry.';return 4;
 }
 desktop_launcher=$(printf '%s\n' "$launcher_raw" | tr -d '\r' | grep -E '^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)*/[A-Za-z0-9_.$]+$' | tail -n1)
 case "$desktop_launcher" in ''|*ResolverActivity*|*ChooserActivity*)
  echo 'No usable secondary desktop launcher was found. This phone needs a compatible desktop launcher or a supported manufacturer desktop mode.';return 4;;
 esac
}

desktop_state_path(){
 # ADB transport names change from USB serial to IP:port over Wi-Fi. The
 # phone's own identity keeps the reboot gate and rollback record consistent.
 setup_serial=$(adb -s "$serial" shell getprop ro.serialno) || return 4
 setup_serial=$(printf '%s' "$setup_serial" | tr -d '\r')
 case "$setup_serial" in ''|unknown|*[!A-Za-z0-9._:-]*) echo 'Could not verify the stable phone identity for desktop setup.';return 4;;esac
 [ "${#setup_serial}" -le 128 ] || return 4
 setup_id=$(printf '%s' "$setup_serial" | sha256sum);setup_id=${setup_id%% *}
 setup_dir="$B/desktop-setup"
 setup_state="$setup_dir/$setup_id.state"
}
desktop_get_setting(){
 setting_raw=$(adb -s "$serial" shell settings get global "$1") || return 1
 setting_value=$(printf '%s' "$setting_raw" | tr -d '\r')
 case "$setting_value" in null|0|1) printf '%s\n' "$setting_value";;*) return 1;;esac
}
desktop_identity(){
 setup_fp=$(adb -s "$serial" shell getprop ro.build.fingerprint) || return 1
 [ -n "$setup_fp" ] || return 1
 setup_fp=$(printf '%s' "$setup_fp" | tr -d '\r' | sha256sum);setup_fp=${setup_fp%% *}
 setup_boot=$(adb -s "$serial" shell cat /proc/sys/kernel/random/boot_id) || return 1
 setup_boot=$(printf '%s' "$setup_boot" | tr -d '\r')
 case "$setup_boot" in ''|*[!A-Za-z0-9._-]*) return 1;;esac
}
desktop_load_state(){
 [ "$(sed -n '1p' "$setup_state")" = DOVEDEX_DESKTOP_SETUP1 ] || return 1
 [ "$(sed -n 's/^identity=//p' "$setup_state")" = "$setup_id" ] || return 1
 [ "$(sed -n 's/^fingerprint=//p' "$setup_state")" = "$setup_fp" ] || return 1
 original_desktop=$(sed -n 's/^desktop=//p' "$setup_state")
 original_freeform=$(sed -n 's/^freeform=//p' "$setup_state")
 setup_previous_boot=$(sed -n 's/^boot=//p' "$setup_state")
 setup_phase=$(sed -n 's/^phase=//p' "$setup_state")
 case "$original_desktop:$original_freeform" in null:null|null:0|null:1|0:null|0:0|0:1|1:null|1:0|1:1) ;;*) return 1;;esac
 case "$setup_previous_boot" in ''|*[!A-Za-z0-9._-]*) return 1;;esac
 case "$setup_phase" in applying|configured) ;;*) return 1;;esac
}
desktop_save_state(){
 mkdir -p "$setup_dir" || return 1
 { printf 'DOVEDEX_DESKTOP_SETUP1\nidentity=%s\nfingerprint=%s\nboot=%s\n' "$setup_id" "$setup_fp" "$setup_boot"
   printf 'desktop=%s\nfreeform=%s\nphase=%s\n' "$original_desktop" "$original_freeform" "$1";
 } > "$setup_state.next" && mv "$setup_state.next" "$setup_state" && sync
}
desktop_restore_one(){
 restore_key=$1;restore_original=$2
 restore_current=$(desktop_get_setting "$restore_key") || return 1
 [ "$restore_current" != "$restore_original" ] || return 0
 # Preserve a later manual change instead of silently overwriting it.
 [ "$restore_current" = 1 ] || return 1
 if [ "$restore_original" = null ];then
  adb -s "$serial" shell settings delete global "$restore_key" >/dev/null || return 1
 else
  adb -s "$serial" shell settings put global "$restore_key" "$restore_original" >/dev/null || return 1
 fi
 [ "$(desktop_get_setting "$restore_key")" = "$restore_original" ]
}
desktop_restore_generic(){
 desktop_state_path || return $?
 if [ ! -e "$setup_state" ];then echo 'No saved Android developer desktop changes for this phone.';return 0;fi
 desktop_identity && desktop_load_state || {
  echo 'Saved desktop settings do not match this phone firmware, or the record is incomplete. The saved originals are retained.';return 5;
 }
 restore_failed=0
 desktop_restore_one force_desktop_mode_on_external_displays "$original_desktop" || restore_failed=1
 desktop_restore_one enable_freeform_support "$original_freeform" || restore_failed=1
 if [ "$restore_failed" = 1 ];then
  echo 'Could not restore every setting. A setting may have changed manually, or permission was refused. Saved originals are retained.';return 5;
 fi
 rm -f "$setup_state";sync
 echo 'Original Android desktop settings restored. Restart the phone to refresh its windowing policy.'
}

desktop_prepare_generic(){
 desktop_generic_capabilities || return $?
 desktop_state_path || return $?
 desktop_identity || { echo 'Could not verify phone session and firmware; setup stopped.';return 4; }
 if [ -e "$setup_state" ];then
  desktop_load_state || { echo 'Saved desktop setup does not match this firmware. Restore or review the saved originals first.';return 5; }
  [ "$setup_phase" = configured ] || { echo 'An earlier setup was interrupted. Choose Restore desktop setup before trying again.';return 5; }
 else
  original_desktop=$(desktop_get_setting force_desktop_mode_on_external_displays) &&
   original_freeform=$(desktop_get_setting enable_freeform_support) || {
   echo 'Could not read the original developer desktop settings; nothing was changed.';return 4;
  }
  if [ "$original_desktop:$original_freeform" = 1:1 ];then
   echo 'Android developer desktop settings are already enabled. Click Open USB / Wi-Fi to try the separate desktop.'
   echo DOVEDEX_SETUP_READY=virtual;return 0
  fi
  desktop_save_state applying || { echo 'Could not save the original settings; nothing was changed.';return 5; }
  if ! adb -s "$serial" shell settings put global force_desktop_mode_on_external_displays 1 >/dev/null ||
     [ "$(desktop_get_setting force_desktop_mode_on_external_displays)" != 1 ] ||
     ! adb -s "$serial" shell settings put global enable_freeform_support 1 >/dev/null ||
     [ "$(desktop_get_setting enable_freeform_support)" != 1 ];then
   echo 'The phone refused desktop setup. Restoring the saved settings...'
   desktop_restore_generic || return 5
   return 5
  fi
  desktop_save_state configured || {
   echo 'Settings changed, but setup completion could not be saved. Choose Restore desktop setup.';return 5;
  }
  setup_previous_boot=$setup_boot
 fi
 if [ "$setup_previous_boot" = "$setup_boot" ];then
  echo 'Android desktop settings saved. Restart the PHONE once, unlock it, then click Open USB / Wi-Fi. Restore desktop setup returns the original settings.'
  echo DOVEDEX_SETUP_RESTART_REQUIRED=1;return 0
 fi
 [ "$(desktop_get_setting force_desktop_mode_on_external_displays):$(desktop_get_setting enable_freeform_support)" = 1:1 ] || {
  echo 'Desktop settings changed after preparation. Restore desktop setup, then prepare again if wanted.';return 4;
 }
 echo 'Android desktop setup is ready to try. Click Open USB / Wi-Fi. Desktop behavior still depends on the phone firmware.'
 echo DOVEDEX_SETUP_READY=virtual
}

desktop_generic_ready(){
 desktop_generic_capabilities || return $?
 desktop_state_path || return $?
 [ "$(desktop_get_setting force_desktop_mode_on_external_displays):$(desktop_get_setting enable_freeform_support)" = 1:1 ] || {
  echo 'Choose Prepare Android desktop over USB first. This Android version needs developer desktop setup.';return 4;
 }
 if [ -e "$setup_state" ];then
  desktop_identity && desktop_load_state || { echo 'Saved desktop setup does not match this firmware. Review or restore the saved settings first.';return 5; }
  [ "$setup_phase" = configured ] || { echo 'Desktop setup was interrupted. Choose Restore desktop setup.';return 5; }
  [ "$setup_previous_boot" != "$setup_boot" ] || { echo 'Restart the PHONE once to finish desktop preparation, then unlock it and open again.';return 4; }
 fi
}

desktop_launch_secondary(){
 # scrcpy creates the display asynchronously. Never launch on phone display 0.
 display_wait=0;new_display=
 while [ "$display_wait" -lt 10 ] && kill -0 "$phone" 2>/dev/null;do
  new_display=$(sed -n 's/.*New display: .* (id=\([0-9][0-9]*\)).*/\1/p' "$B/diagnostics/scrcpy-server.log" | tail -n1)
  case "$new_display" in ''|0|*[!0-9]*) sleep 1;display_wait=$((display_wait+1));;*) break;;esac
 done
 case "$new_display" in ''|0|*[!0-9]*)
  echo 'The phone did not create a separate desktop display. See the scrcpy-server diagnostic log; this firmware may restrict virtual desktops.';return 5;;
 esac
 launcher_start=$(adb -s "$serial" shell am start --display "$new_display" --user current -a android.intent.action.MAIN -c android.intent.category.SECONDARY_HOME -n "$desktop_launcher" 2>&1) || {
  echo 'The phone refused its secondary desktop launcher. No phone-screen fallback was started.';return 5;
 }
 if printf '%s\n' "$launcher_start" | grep -Eq 'Error:|Exception|Permission Denial';then
  echo 'The phone refused its secondary desktop launcher. See diagnostics/desktop-launch.log.'
  printf '%s\n' "$launcher_start" > "$B/diagnostics/desktop-launch.log";return 5
 fi
 printf '%s\n' "$launcher_start" > "$B/diagnostics/desktop-launch.log"
 echo "Separate Android desktop started on display $new_display."
}
