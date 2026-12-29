#!/bin/sh
# Wireless test: START by itself after a restart. Run by btstack_wrapper.sh, once
# per boot, only when "Start by itself" was switched on in the menu, or a hotspot
# channel or width was chosen (then only the hotspot is set, nothing is started).
# Guard: the count in /mnt/ota/aabt/boots goes up before each start. It goes back to 0
# when the unit still runs 10 s after the start and no phone has come: a plug-in hybrid
# wakes the unit while it charges, with nobody in the car, and that is no crash (issue 12).
# When a phone comes, the count is put back until Android Auto or CarPlay has run for
# 10 s, or the unit for 90 s. After three starts in a row that did not last, one is left
# out and the next one tries again: a unit that does crash comes up normally every other
# time, so that it can be switched off. "Skip one after 3 short starts: OFF" (skip_off) leaves
# none out, whatever the count says; in update mode nothing starts either way.
exec 3>&- 4>&- 5>&- 6>&- 7>&- 8>&- 9>&-      # nothing of the launcher's stays open
PATH=$PATH:/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
unset LD_PRELOAD AABT_ON
A=/mnt/app/eso/aabt
G=/mnt/ota/aabt
L=/tmp/wlaa.boot
# the settings page shows how this start went ("Last start by itself"), so nobody needs the card for it
page() { if [ -f $A/page.sh ]; then sh $A/page.sh < /dev/null > /dev/null 2>&1; fi; }
left_out() { echo "$1" > $L; page; exit 0; }
if [ -f $L ] || [ -f $A/off ] || [ ! -f $A/unit.conf ]; then exit 0; fi
AUTO=0; RADIO=0
if [ -f $A/autostart ]; then AUTO=1; fi
if [ -f $A/hotspot_channel ] || [ -f $A/hotspot_width ]; then RADIO=1; fi
if [ $AUTO$RADIO = 00 ]; then exit 0; fi
echo "waiting for the unit" > $L
. $A/unit.conf
if [ -r /dev/ooc/startup ]; then
    MODE=`cat /dev/ooc/startup 2>/dev/null`
    if [ "$MODE" != normal ]; then left_out "not started: the unit is in mode $MODE"; fi
fi
n=0
while [ ! -e $USB_NODE ] || [ ! -f /tmp/uaputl.cfg ]; do
    sleep 2; n=$((n+1))
    if [ $n -ge 60 ]; then break; fi
done
sleep ${AABT_SETTLE:-5}
N=`cat $G/boots 2>/dev/null`
case "$N" in 0|1|2|3) ;; *) N=0 ;; esac
SKIP=1
if [ -f $A/skip_off ]; then SKIP=0; N=0; fi
if [ $N -ge 3 ]; then
    echo 2 > $G/boots 2>/dev/null
    sync
    left_out "NOT STARTED this time: the last starts did not last (the car went off within 90 s, or the unit restarted). Start it by hand now; the next start of the unit tries again"
fi
mkdir -p $G 2>/dev/null
N=$((N+1))
echo $N > $G/boots 2>/dev/null
sync
if [ $SKIP -eq 1 ] && [ "`cat $G/boots 2>/dev/null`" != $N ]; then left_out "not started: cannot keep count in $G"; fi
if [ $AUTO -eq 1 ]; then echo "started by itself:" > $L; else echo "only the hotspot's channel and width:" > $L; fi
if [ $AUTO -eq 1 ] && [ -f $A/wlaa_hotspot ]; then
    $A/wlaa_hotspot find < /dev/null > /dev/null 2>&1 &       # the password, ready before the phone asks
fi
if [ $RADIO -eq 1 ] && [ -f $A/wlaa_hotspot ] && [ ! -f /tmp/wlaa.hotspot_watch ]; then
    : > /tmp/wlaa.hotspot_watch
    $A/wlaa_hotspot radio < /dev/null > /dev/null 2>&1
    echo "hotspot running on: `$A/wlaa_hotspot running < /dev/null 2>/dev/null` (channel, MHz)" >> $L
    WLAA_RADIO=done; export WLAA_RADIO                         # wlaa_start.sh need not wait for it again
    $A/wlaa_hotspot watch < /dev/null > /dev/null 2>&1 &      # again whenever the unit starts its hotspot anew
fi
if [ $AUTO -eq 1 ]; then sh $A/wlaa_start.sh >> $L 2>&1; page; fi
t=0; C=$N
while [ $t -lt ${AABT_PROVEN:-90} ]; do
    sleep 5; t=$((t+5))
    if [ -f /tmp/wlaa.active ] || grep -q '^state=' /ramdisk/wlcp/hmi/session 2>/dev/null; then sleep ${AABT_RUNS:-10}; break; fi
    if [ -f /tmp/wlaa.phone ] || [ -f /tmp/wcp.active ]; then
        if [ $C -eq 0 ]; then C=$N; echo $C > $G/boots; sync; fi
    elif [ $C -ne 0 ] && [ $t -ge ${AABT_QUIET:-10} ]; then
        C=0; echo 0 > $G/boots; sync
    fi
done
echo 0 > $G/boots
exit 0
