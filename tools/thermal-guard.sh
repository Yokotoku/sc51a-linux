#!/bin/sh
# SPDX-License-Identifier: MIT
# SC-51A thermal guard (Claude): cap the CPU frequency by BATTERY temperature.
# The SoC protects itself (hardware LMh ~85 C, Linux trips 90/95 C); the battery does not.
# Measured 2026-11-21 (docs/power.md): an all-core load at 1.4 GHz keeps the SoC at ~65 C,
# but heats the battery 30 -> 37 C in 12 min. This guard steps the cap down/up by battery temp.
#
# Battery temperature: IIO channel labelled batt_wpc_therm (PM8150L, validated by hand heat).
# Levels (scaling_max_freq of policy0 / policy4 / policy7, kHz), index 0 = lowest:
#   0  691200 /  710400 /  844800
#   1 1075200 / 1056000 / 1075200
#   2 1420800 / 1382400 / 1401600
#   3 1804800 / 1766400 / 1747200
#   4 1804800 / 2150400 / 2169600
#   5 hardware max (no cap)
# Rules (every IV s):  bat >= EMERG -> level 0 at once
#                      bat >= DOWN  -> one level down, if >= HOLD_DOWN s since the last change
#                                      (the battery reacts in minutes; avoid dropping to 0 at once)
#                      bat <= UP    -> one level up, if >= HOLD s since the last change
#                      battery sensor invalid (therm-lib.sh: unreadable, < 0 C, stuck 10 min; see there) -> use the hottest VALID fallback sensor (FB_LABELS, board
#                      thermistors that read 7-12 C ABOVE the battery under load, so the same thresholds act
#                      earlier = safe side); no valid fallback -> level SAFE
#                      battery sensor > 90 C (short circuit or real) -> level 0 at once (emergency)
#                      SoC >= SOC_HOT -> one level down every cycle (added 2026-11-25: CPU+GPU at full clock
#                                      reached 85 C in ~2 s while the battery was cool; journal #53)
#                      going up also needs SoC < SOC_UP
# Fallback thresholds (2026-12-04, journal #115, user: "judge by the hottest sensor"; cool-steps #112): while the
# battery sensor is invalid the board thermistors are judged with THEIR OWN thresholds FB_DOWN / FB_UP / FB_EMERG
# (the battery ones, 35/33/38 C, dropped to level 0 at about 38 C on chg_therm, i.e. almost at idle with a warm
# room), and the level is capped at FB_TOP (2 = 1.4 GHz / 441 MHz: SoC 64.5 C and no battery drain at the
# 1500 mA input, with extra cooling; level 3+ pins the SoC at 85 C). With a valid battery sensor: as before.
# GPU (Adreno 650 devfreq, appears once msm is loaded): max_freq per level
#   0 305 / 1 400 / 2 441.6 / 3 490 / 4 525 / 5 hardware max (587) MHz
#   re-applied every cycle (the GPU device can appear after the guard started).
# Last resort (2026-12-13, journal #171/#172): level 0 is the lowest cap, so the board could still warm
# up. Level 0 AND a valid board sensor >= FB_OFF for FB_OFF_S s in a row -> clean power-off with the RTC alarm at
# +OFF_WAKE_S, so the phone comes back by itself once cool. Respects shutdown inhibitors (retried). Not with the
# battery sensor. FB_OFF=0 disables it; /srv/claude/thermal-off.disable or OFF_DRY=1: log "WOULD POWEROFF" only.
# Exit/TERM: caps restored to hardware max.
# Test: thermal-guard.sh --apply-level N   (set caps once and exit; no loop)
# usage: thermal-guard.sh <log> [interval-s] [status-every-n]
L=${1:?log}; IV=${2:-10}; SN=${3:-60}
DOWN=35000; UP=33000; EMERG=38000; HOLD=60; HOLD_DOWN=60; SAFE=1; TOP=5
SOC_HOT=80000; SOC_UP=70000
FB_DOWN=${FB_DOWN:-50000}; FB_UP=${FB_UP:-45000}; FB_EMERG=${FB_EMERG:-58000}; FB_TOP=${FB_TOP:-2}
FB_OFF=${FB_OFF:-62000}; FB_OFF_S=${FB_OFF_S:-60}; OFF_WAKE_S=${OFF_WAKE_S:-1800}
WAKE=${WAKE:-/sys/class/rtc/rtc0/wakealarm}; OFF_CMD=${OFF_CMD:-systemctl poweroff --check-inhibitors=yes}; OFF_DISABLE=${OFF_DISABLE:-/srv/claude/thermal-off.disable}
LV0=691200:710400:844800
LV1=1075200:1056000:1075200
LV2=1420800:1382400:1401600
LV3=1804800:1766400:1747200
LV4=1804800:2150400:2169600
GPUF0=305000000; GPUF1=400000000; GPUF2=441600000; GPUF3=490000000; GPUF4=525000000
GPU=/sys/class/devfreq/3d00000.gpu
# BT_LABEL=none would ignore the battery and use only the FB_* rules: not for a phone with its battery in place.
BT_LABEL=${BT_LABEL:-batt_wpc_therm}
FB_LABELS="skin_therm wf_therm chg_therm cf_therm skin_msm_therm pm8150l_die_temp"   # cf_therm since c39 (journal #95), skin_msm_therm since 2026-12-04 (#115, hottest board thermistor near the SoC), pm8150l_die_temp since 2026-12-11 (#142); not usb_therm, xo/pa (fixed values)
. "$(dirname "$0")/therm-lib.sh"
P=/sys/devices/system/cpu/cpufreq

maxt() { m=0; for z in /sys/class/thermal/thermal_zone*/temp; do t=$(cat "$z" 2>/dev/null) || continue; [ "${t:-0}" -gt "$m" ] && m=$t; done; echo "$m"; }
apply() { # level
  gpu_apply "$1"
  if [ "$1" -ge "$TOP" ]; then
    for p in 0 4 7; do cat "$P/policy$p/cpuinfo_max_freq" > "$P/policy$p/scaling_max_freq"; done
  else
    eval v=\$LV$1
    IFS=: read a b c <<EOF
$v
EOF
    echo "$a" > "$P/policy0/scaling_max_freq"; echo "$b" > "$P/policy4/scaling_max_freq"; echo "$c" > "$P/policy7/scaling_max_freq"
  fi
}
gpu_apply() { # level; no-op when the GPU devfreq does not exist yet
  [ -w "$GPU/max_freq" ] || return 0
  if [ "$1" -ge "$TOP" ]; then want=$(tr ' ' '\n' < "$GPU/available_frequencies" | sort -n | tail -1)
  else eval want=\$GPUF$1; fi
  [ "$(cat "$GPU/max_freq")" = "$want" ] || echo "$want" > "$GPU/max_freq"
}
caps() { g=-; [ -r "$GPU/max_freq" ] && g=$(( $(cat $GPU/max_freq) / 1000000 )); echo "$(( $(cat $P/policy0/scaling_max_freq) / 1000 ))/$(( $(cat $P/policy4/scaling_max_freq) / 1000 ))/$(( $(cat $P/policy7/scaling_max_freq) / 1000 )) gpu=$g"; }
log() { echo "$(cut -d' ' -f1 /proc/uptime) $*" >> "$L"; sync "$L" 2>/dev/null; }

hot_since=; off_logged=
over_temp() { # board temperature source uptime_s; called every cycle
  if [ "$FB_OFF" -le 0 ] || [ "$2" = bat ] || [ "$LEVEL" -gt 0 ]; then hot_since=; return; fi
  case "$1" in ''|*[!0-9]*) hot_since=; return;; esac
  if [ "$1" -lt "$FB_OFF" ]; then hot_since=; off_logged=; return; fi
  [ -n "$hot_since" ] || { hot_since=$3; log "HOT $2=$1 >= $FB_OFF at level 0: power off in ${FB_OFF_S}s if it stays"; }
  [ $(($3 - hot_since)) -ge "$FB_OFF_S" ] || return 0
  if [ "${OFF_DRY:-0}" = 1 ] || [ -e "$OFF_DISABLE" ]; then
    [ -n "$off_logged" ] || { log "WOULD POWEROFF: $2=$1 (dry-run)"; off_logged=1; }; return 0; fi
  { echo 0 > "$WAKE"; echo "+$OFF_WAKE_S" > "$WAKE"; } 2>/dev/null; w=$(cat "$WAKE" 2>/dev/null)
  log "POWEROFF: $2=$1 >= $FB_OFF for ${FB_OFF_S}s at level 0; RTC alarm ${w:-NOT set} (+${OFF_WAKE_S}s)"
  logger -t x1q-thermal-guard "board $2 $1 mC for ${FB_OFF_S}s at the lowest clocks: power off, back in ${OFF_WAKE_S}s" 2>/dev/null
  sync
  if $OFF_CMD; then sleep 600; fi
  log "poweroff refused (inhibitor?): retry"; echo 0 > "$WAKE" 2>/dev/null; hot_since=$3
}

if [ "$L" = "--apply-level" ]; then apply "${2:?level}"; echo "level $2: $(caps)"; exit 0; fi
trap 'apply $TOP; log "EXIT caps restored $(caps)"; exit 0' TERM INT
LEVEL=$TOP; apply $LEVEL; last=0; n=0; sens_prev=
log "# start fb=$(echo $FB_LABELS | tr ' ' ,) fb_down=$FB_DOWN fb_up=$FB_UP fb_emerg=$FB_EMERG fb_top=$FB_TOP fb_off=$FB_OFF/${FB_OFF_S}s stuck_s=$THERM_STUCK_S iv=$IV down=$DOWN up=$UP emerg=$EMERG soc_hot=$SOC_HOT soc_up=$SOC_UP hold=$HOLD hold_down=$HOLD_DOWN safe=$SAFE caps=$(caps)"
while :; do
  up=$(cut -d' ' -f1 /proc/uptime); upi=${up%.*}
  bt=$(therm_read "$BT_LABEL"); therm_check "$BT_LABEL" "$bt" "$upi"; bok=$TC_OK; bwhy=$TC_WHY
  st=$(maxt); new=$LEVEL; why=hold; src=bat; sens="$BT_LABEL:$bwhy"
  if [ "$bok" = 0 ] && [ "$bwhy" != high ]; then
    therm_fallback "$upi" $FB_LABELS
    if [ -n "$FB_V" ]; then bt=$FB_V; src=$FB_L; sens="$sens -> $FB_L"; else bt=; sens="$sens -> none"; fi
    [ -n "$FB_BAD" ] && sens="$sens (bad:$FB_BAD)"
  fi
  skey=$(printf '%s' "$sens" | tr -d 0-9)        # log on a change of state, not of the stuck seconds
  if [ "$skey" != "$sens_prev" ]; then log "SENSOR $sens"; sens_prev=$skey; fi
  if [ "$src" = bat ]; then dn=$DOWN; upt=$UP; em=$EMERG; top=$TOP; else dn=$FB_DOWN; upt=$FB_UP; em=$FB_EMERG; top=$FB_TOP; fi
  case "$bt" in
    ''|*[!0-9-]*) new=$SAFE; why=bat_invalid_no_fallback ;;
    *)
      if [ "$bok" = 0 ] && [ "$bwhy" = high ]; then new=0; why=bat_over_90C
      elif [ "$bt" -ge "$em" ]; then new=0; why=emerg
      elif [ "$LEVEL" -gt "$top" ]; then new=$top; why=fb_top
      elif [ "${st:-0}" -ge "$SOC_HOT" ]; then
        if [ "$LEVEL" -gt 0 ]; then new=$((LEVEL - 1)); why=soc_hot; fi
      elif [ "$bt" -ge "$dn" ]; then
        if [ "$LEVEL" -gt 0 ] && [ $((upi - last)) -ge "$HOLD_DOWN" ]; then new=$((LEVEL - 1)); why=down; fi
      elif [ "$bt" -le "$upt" ] && [ "${st:-0}" -lt "$SOC_UP" ] && [ "$LEVEL" -lt "$top" ] && [ $((upi - last)) -ge "$HOLD" ]; then
        new=$((LEVEL + 1)); why=up
      fi ;;
  esac
  gpu_apply "$LEVEL"
  if [ "$new" != "$LEVEL" ]; then
    apply "$new"; LEVEL=$new; last=$upi
    log "SET level=$LEVEL $why bat_mC=$bt src=$src soc_max_mC=$st caps=$(caps)"
  elif [ $((n % SN)) -eq 0 ]; then
    log "STATUS level=$LEVEL $why bat_mC=$bt src=$src soc_max_mC=$st caps=$(caps)"
  fi
  over_temp "$bt" "$src" "$upi"
  n=$((n + 1)); sleep "$IV"
done
