#!/bin/sh
# SPDX-License-Identifier: MIT
# SC-51A charge controller (Claude). Battery protection first (user decision):
#   never full charge; stop at SOC_HI, resume at SOC_LO, only within TEMP_MIN..TEMP_MAX,
#   hard stop at VCELL_MAX regardless of SOC. Battery is 5 years old: do not trust SOC alone.
# MODE=observe : READ-ONLY. Logs what it WOULD do. Never writes to the charger.
#   (observe never calls chg-write.)
# Reads via i2c-read-words (register pointer + 2-byte read only) and sysfs IIO (temperature).
# MODE=active  : controls charging through chg-write (allow-listed, CAS, readback):
#   ON  -> CHG_EN=1 (0xC0 bit7) and kick the charger watchdog (0xBD WDTCLR) every cycle
#   OFF -> CHG_EN=0, no kicks. Exit/TERM -> CHG_EN=0.
#   Fail-safe: if this script dies, the watchdog expires and the charger stops by itself;
#   CV is held at 4.00 V and CC at 100 mA (re-applied if they drift); the USB input limit is set to
#   2500 mA (ILIM_CODE) at start and re-applied with them.
# Charges at 100 mA (the charger's minimum), SOC 35..50 %, CV 4.00 V, VCELL stop 3.90 V, input limit 2500 mA.
# CHG_TEMP_GATE=1 (default): only while the battery thermistor reads 10..35 C; unreadable -> no charging. Never
# set it to 0 on a phone: nothing would stop charging a hot or cold cell.
# usage: charge-ctl.sh <log> [interval-s] [observe|active] [tool-dir]
LOG=${1:?log}; IV=${2:-30}; MODE=${3:-observe}; T=${4:-/tmp}
R=$T/i2c-read-words; W=$T/chg-write
case "$MODE" in observe|active) ;; *) echo "bad mode" >&2; exit 2;; esac
CV_CODE=0; CC_CODE=2; CUR_ALERT_MA=250
# USB input current limit (0xC0 CHGIN_ILIM bits 6:0, code x 25 mA; 0x13 = 475 mA boot default,
# 0x3C = 1500 mA, 0x64 = 2500 mA). User decision 2026-11-22: set 1500 mA at boot (load peaks otherwise drain the
# battery); 2026-12-11: 2500 mA (no battery drain at all, journal #141; chg-write allows up to 0x64).
ILIM_CODE=100
# Drain mode (to discharge the battery under load): while /run/x1q/charge-drain exists,
# charging stays OFF and the input limit is 400 mA (code 0x10, chg-write's minimum) so a load is partly fed by the battery.
# /run is tmpfs: a reboot always returns to normal. Driven by tools/battery-drain.sh.
# Hold: while HOLD_FLAG exists charging stays OFF at any SOC (input limit normal).
# It is on persistent storage on purpose; remove it to charge again: sudo rm /var/lib/x1q/charge-hold
HOLD_FLAG=${HOLD_FLAG:-/var/lib/x1q/charge-hold}
DRAIN_FLAG=${DRAIN_FLAG:-/run/x1q/charge-drain}; ILIM_NORMAL=$ILIM_CODE; ILIM_DRAIN=16; DRAIN=0
SOC_HI=50; SOC_LO=35; TEMP_MIN=10; TEMP_MAX=35; TEMP_RESUME=32; VCELL_MAX=3900; CHG_MA=100
# Starting is delayed until MIN_DWELL s after the last change; stopping is always immediate.
MIN_DWELL=300
STATE=OFF; n=0; last_change=0

# Temperature: the battery thermistor batt_wpc_therm (PM8150L GPIO1_100K_PU, what Samsung uses). The MAX77705 FG
# temperature is NOT real on this board. therm-lib.sh: invalid = < 0 C, > 90 C, stuck 10 min.
CHG_TEMP_GATE=${CHG_TEMP_GATE:-1}
CHG_TEMP_LABELS=${CHG_TEMP_LABELS:-"batt_wpc_therm"}
. "$(dirname "$0")/therm-lib.sh"
sens_prev=
rb() { "$R" /dev/i2c-0 0x69 "$1" 2>/dev/null | sed -n 's/.*dec=//p' | awk '{print $1%256}'; }
w() { # reg expected new
  out=$("$W" /dev/i2c-0 "$1" "$2" "$3" 2>&1); rc=$?
  echo "$(cut -d' ' -f1 /proc/uptime) WRITE reg=$1 $2->$3 rc=$rc $out" >> "$LOG"; return $rc
}
hexb() { printf '0x%02x' "$1"; }
chg_off() {
  c=$(rb 0xC0); [ -n "$c" ] || return 1
  [ $((c & 0x80)) -eq 0 ] && return 0
  w 0xC0 "$(hexb $c)" "$(hexb $((c & 0x7F)))"
}
chg_on_kick() {
  c=$(rb 0xC0); d=$(rb 0xBD); [ -n "$c" ] && [ -n "$d" ] || return 1
  if [ $((c & 0x80)) -eq 0 ]; then w 0xC0 "$(hexb $c)" "$(hexb $((c | 0x80)))" || return 1; fi
  w 0xBD "$(hexb $d)" "$(hexb $(( (d & 0xFC) | 0x01 )))"
}
unlock() { # CHGPROT (0xBD bits 3:2) must be 11 or the charger ignores CC/CV/ILIM/CHG_EN writes (journal #141)
  bd=$(rb 0xBD); [ -n "$bd" ] || return 1
  [ $((bd & 0x0C)) -eq 12 ] && return 0
  w 0xBD "$(hexb $bd)" "$(hexb $((bd | 0x0C)))"
}
ensure_cfg() {
  unlock || return 1
  b9=$(rb 0xB9); bb=$(rb 0xBB); [ -n "$b9" ] && [ -n "$bb" ] || return 1
  [ $((b9 & 0x3F)) -ne $CC_CODE ] && { w 0xB9 "$(hexb $b9)" "$(hexb $(( (b9 & 0xC0) | CC_CODE )))" || return 1; }
  [ $((bb & 0x3F)) -ne $CV_CODE ] && { w 0xBB "$(hexb $bb)" "$(hexb $(( (bb & 0xC0) | CV_CODE )))" || return 1; }
  c0=$(rb 0xC0); [ -n "$c0" ] || return 1
  [ $((c0 & 0x7F)) -ne $ILIM_CODE ] && { w 0xC0 "$(hexb $c0)" "$(hexb $(( (c0 & 0x80) | ILIM_CODE )))" || return 1; }
  return 0
}
if [ "$MODE" = active ]; then
  trap 'chg_off; echo "$(cut -d" " -f1 /proc/uptime) EXIT chg_off" >> "$LOG"; exit 0' TERM INT
  ensure_cfg || { echo "# ensure_cfg failed at start; staying OFF" >> "$LOG"; chg_off; }
fi
echo "# start $(cut -d' ' -f1 /proc/uptime) mode=$MODE ilim_code=$ILIM_CODE soc_hi=$SOC_HI soc_lo=$SOC_LO temp=$TEMP_MIN..$TEMP_MAX(resume<=$TEMP_RESUME) dwell=$MIN_DWELL vcell_max=$VCELL_MAX chg_ma=$CHG_MA temp_gate=$CHG_TEMP_GATE temp_sensors=$(echo $CHG_TEMP_LABELS | tr " " ,)" >> "$LOG"
while :; do
  up=$(cut -d' ' -f1 /proc/uptime)
  d=0; [ -e "$DRAIN_FLAG" ] && d=1
  if [ $d != $DRAIN ]; then
    DRAIN=$d; ILIM_CODE=$ILIM_NORMAL; [ $d = 1 ] && ILIM_CODE=$ILIM_DRAIN
    echo "$up DRAIN=$d ilim_code=$ILIM_CODE" >> "$LOG"
    [ "$MODE" = active ] && { chg_off; ensure_cfg || echo "$up ERROR ensure_cfg failed (drain=$d)" >> "$LOG"; }
  fi
  fg=$("$R" /dev/i2c-0 0x36 0x06 0x09 0x0A 2>/dev/null | sed -n 's/.*dec=//p' | tr '\n' ' ')
  therm_fallback "${up%.*}" $CHG_TEMP_LABELS; bt=${FB_V:-NA}
  sens="hottest=${FB_L:-none} bad=$(echo $FB_BAD | sed 's/stuck[0-9]*s/stuck/g')"
  if [ "$sens" != "$sens_prev" ]; then echo "$up SENSOR $sens value=${FB_V:-none}" >> "$LOG"; sens_prev=$sens; fi
  ch=$("$R" /dev/i2c-0 0x69 0xB2 0xB4 2>/dev/null | sed -n 's/.*dec=//p' | tr '\n' ' ')
  # decide: prints "STATE REASON soc vcell temp cur chgin chg_dtls"
  dec=$(echo "$STATE $fg $bt $ch" | awk -v gate=$CHG_TEMP_GATE -v hi=$SOC_HI -v lo=$SOC_LO -v tmin=$TEMP_MIN -v tmax=$TEMP_MAX -v tres=$TEMP_RESUME -v vmax=$VCELL_MAX '
    function s16(x){v=x+0; return v>=32768?v-65536:v}
    { prev=$1
      if (NF < 7) { print "OFF fg_or_chg_read_error NA NA NA NA NA NA"; exit }
      if ($5 == "NA" && gate) { print "OFF bat_temp_unavailable NA NA NA NA NA NA"; exit }
      if ($5 == "NA") $5 = -273000
      soc=$2/256; vc=$3*0.078125; cur=s16($4)*0.3125; t=$5/1000
      intok=$6%256; chgin=int(intok/64)%2; dtls=int($7%256)%16
      st=prev; r="hold"
      if (!chgin)            { st="OFF"; r="no_input" }
      else if (gate && t < tmin) { st="OFF"; r="temp_low" }
      else if (gate && t > tmax) { st="OFF"; r="temp_high" }
      else if (vc >= vmax)   { st="OFF"; r="vcell_max" }
      else if (soc >= hi)    { st="OFF"; r="soc_hi" }
      else if (gate && prev == "OFF" && t > tres) { st="OFF"; r="temp_wait_resume" }
      else if (soc <= lo)    { st="ON";  r="soc_lo" }
      printf "%s %s %.1f %.0f %.1f %.1f %d %x\n", st, r, soc, vc, t, cur, chgin, dtls }')
  set -- $dec; new=$1; reason=$2
  [ $DRAIN = 1 ] && { new=OFF; dec="OFF drain ${dec#* * }"; }
  [ $DRAIN = 0 ] && [ -e "$HOLD_FLAG" ] && { new=OFF; dec="OFF hold_flag ${dec#* * }"; }
  upi=${up%.*}
  if [ "$new" = ON ] && [ "$STATE" = OFF ] && [ $((upi - last_change)) -lt "$MIN_DWELL" ] && [ "$last_change" -ne 0 ]; then
    new=OFF; dec="OFF dwell_wait ${dec#* * }"
  fi
  if [ "$new" != "$STATE" ] || [ $((n % 20)) -eq 0 ]; then
    tag=STATUS; [ "$new" != "$STATE" ] && tag="WOULD_SET_$new"; [ "$MODE" = active ] && [ "$new" != "$STATE" ] && tag="SET_$new"
    echo "$up $tag $dec" >> "$LOG"; sync "$LOG" 2>/dev/null
  fi
  if [ "$MODE" = active ]; then
    # current sanity while charging (FG current, mA, 5th field of dec)
    curma=$(echo "$dec" | awk '{printf "%d", $6}')
    if [ "$new" = ON ] && [ "${curma:-0}" -gt "$CUR_ALERT_MA" ]; then
      new=OFF; echo "$up ALERT current ${curma}mA > ${CUR_ALERT_MA}mA -> OFF" >> "$LOG"
    fi
    if [ "$new" = ON ]; then
      ensure_cfg && chg_on_kick || { new=OFF; echo "$up ERROR write failed -> OFF" >> "$LOG"; chg_off; }
    else
      chg_off || echo "$up ERROR chg_off failed" >> "$LOG"
      # keep CC/CV/ILIM in place while idle too (they may be reset, e.g. by a cable replug)
      [ $((n % 20)) -eq 0 ] && { ensure_cfg || echo "$up ERROR ensure_cfg failed (OFF)" >> "$LOG"; }
    fi
  fi
  [ "$new" != "$STATE" ] && last_change=$upi
  STATE=$new; n=$((n+1)); sleep "$IV"
done
