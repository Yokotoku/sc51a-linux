# SC-51A thermistor sanity checks (Claude, 2026-11-30; sourced by thermal-guard.sh and charge-ctl.sh).
# Why: a thermistor can break (open/short) or get stuck; its reading must not be trusted then.
# A reading is INVALID when:
#   unreadable / not a number
#   low   : < THERM_MIN (0 C)      (open circuit reads very low, e.g. xo_therm -40 C)
#   high  : > THERM_MAX (90 C)     (short circuit reads very high; for the battery the caller treats
#                                   this as an emergency, not as "ignore")
#   stuck : exactly the same value (m°C) for THERM_STUCK_S s. Real channels change every few seconds
#           (2026-11-30: 30 samples in 60 s, longest identical run 4 samples = 8 s; xo_therm 30 of 30).
# State for "stuck" lives in shell variables, so therm_check must run in the main shell (not in $(...)).
# Test: IIO_DIR can point to a fake tree (tools/therm-lib-test.sh).
IIO_DIR=${IIO_DIR:-/sys/bus/iio/devices}
THERM_MIN=${THERM_MIN:-0}; THERM_MAX=${THERM_MAX:-90000}; THERM_STUCK_S=${THERM_STUCK_S:-600}

therm_read() { # label -> m°C on stdout (empty if the channel does not exist or cannot be read)
  for l in "$IIO_DIR"/iio:device*/in_temp*_label; do
    [ -e "$l" ] || continue
    [ "$(cat "$l" 2>/dev/null)" = "$1" ] && { cat "${l%_label}_input" 2>/dev/null; return; }
  done
}

therm_check() { # label value now_s -> TC_OK=1|0, TC_WHY=ok|unreadable|low|high|stuck<N>s
  _k=$(printf '%s' "$1" | tr -c 'A-Za-z0-9_' _); _v=$2; _now=$3
  case "$_v" in ''|-|*[!0-9-]*) TC_OK=0; TC_WHY=unreadable; eval "TS_${_k}_v=; TS_${_k}_t="; return ;; esac
  eval "_pv=\${TS_${_k}_v:-}; _pt=\${TS_${_k}_t:-}"
  if [ "$_v" != "$_pv" ]; then eval "TS_${_k}_v=\$_v; TS_${_k}_t=\$_now"; _pt=$_now; fi
  if [ "$_v" -lt "$THERM_MIN" ]; then TC_OK=0; TC_WHY=low
  elif [ "$_v" -gt "$THERM_MAX" ]; then TC_OK=0; TC_WHY=high
  elif [ $((_now - _pt)) -ge "$THERM_STUCK_S" ]; then TC_OK=0; TC_WHY="stuck$((_now - _pt))s"
  else TC_OK=1; TC_WHY=ok; fi
}

therm_fallback() { # now_s label... -> FB_V (max valid m°C, empty if none), FB_L (its label), FB_BAD ("label:why ...")
  _now=$1; shift; FB_V=; FB_L=; FB_BAD=
  for _l in "$@"; do
    _x=$(therm_read "$_l"); therm_check "$_l" "$_x" "$_now"
    if [ "$TC_OK" = 1 ]; then
      if [ -z "$FB_V" ] || [ "$_x" -gt "$FB_V" ]; then FB_V=$_x; FB_L=$_l; fi
    else FB_BAD="$FB_BAD $_l:$TC_WHY"; fi
  done
}
