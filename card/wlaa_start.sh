#!/bin/sh
# Wireless Android Auto and CarPlay: START, until the next restart. Makes sure the
# hotspot is on, finds its password, then starts what is switched on:
#   Android Auto: the virtual USB phone goes into the unit's USB system
#   CarPlay (step 1): the helper that talks to the iPhone over Bluetooth
# Apart from the hotspot switch nothing is written to the unit.
# Logs: /tmp/wlaa.log, /tmp/wcp.log, /tmp/wlaa_hotspot.log.
PATH=$PATH:/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/usr/bin
export PATH
exec 3>&- 4>&- 5>&- 6>&- 7>&- 8>&- 9>&-      # nothing of the page's stays open
A=/mnt/app/eso/aabt
SO=/tmp/devu-wlaa.so
if [ ! -f $A/unit.conf ] || [ ! -f $A/devu-wlaa.so ]; then echo "Not installed: use Install first, then restart."; exit 1; fi
. $A/unit.conf
if [ -f $A/off ]; then echo "Everything is switched off (menu: Everything here), then restart."; exit 1; fi
if [ -f /mnt/ota/mib2h/failed ]; then echo "SWITCHED OFF by the safety net: `cat /mnt/ota/mib2h/failed`. Green menu > Wireless > 7 switches it on again, then restart."; exit 1; fi
if [ ! -f /tmp/aabt.started ]; then echo "Installed, but not running yet: restart the unit first."; exit 1; fi
if [ -f $A/aa_off ] && [ ! -f $A/cp_on ]; then echo "Android Auto and CarPlay are both switched off."; exit 1; fi

# The hotspot: on, and its password known (nobody has to type it).
hotspot()
{
    if [ ! -f $A/wlaa_hotspot ]; then return 0; fi
    H=`$A/wlaa_hotspot on < /dev/null 2>/dev/null`
    echo "$H"
    case "$H" in *"was off"*) WLAA_RADIO=; sleep ${AABT_HOTSPOT_WAIT:-6} ;; esac     # it comes up first, then we listen on it
    if [ "$WLAA_RADIO" != done ]; then $A/wlaa_hotspot radio < /dev/null > /dev/null 2>&1; fi      # the chosen channel and width, before a phone comes
    if [ ! -f /tmp/wlaa.hotspot_watch ]; then
        : > /tmp/wlaa.hotspot_watch
        $A/wlaa_hotspot watch < /dev/null > /dev/null 2>&1 &
    fi
    return 0
}
# The car's own Wi-Fi: normal, paused (while a phone is connected) or off.
wifi_helper()
{
    if [ ! -f $A/wlaa_wifi ] || [ -z "$STA_IF" ]; then return 0; fi
    if [ -f $A/wifi_mode ]; then cat $A/wifi_mode > /tmp/wlaa.wifi_mode; else echo paused > /tmp/wlaa.wifi_mode; fi
    if [ ! -f /tmp/wlaa.wifi_helper ]; then
        : > /tmp/wlaa.wifi_helper
        $A/wlaa_wifi $STA_IF < /dev/null > /dev/null 2>&1 &
    fi
    return 0
}
start_aa()
{
    if [ -f /tmp/wlaa.loaded ]; then
        if grep -q "stopped until the next restart" /tmp/wlaa.log 2>/dev/null; then
            echo "Android Auto stopped after three failed starts: restart the unit to try again."; return 1
        fi
        : > /tmp/wlaa.ask                # a phone that has left without closing its channel is asked again (aa_again in aabt_probe.c)
        if [ -f /tmp/wlaa.off ]; then rm -f /tmp/wlaa.off; echo "Android Auto: on again."; else echo "Android Auto: already running."; fi
        return 0
    fi
    SZ=`wc -c < /sbin/io-usb 2>/dev/null | sed 's/ //g'`
    if [ "$SZ" != "$IOUSB_SIZE" ]; then echo "The USB program is $SZ bytes, not $IOUSB_SIZE. Android Auto not started."; return 1; fi
    cp $A/devu-wlaa.so $SO 2>/dev/null
    S1=`wc -c < $A/devu-wlaa.so | sed 's/ //g'`
    S2=`wc -c < $SO 2>/dev/null | sed 's/ //g'`
    if [ "$S1" != "$S2" ]; then rm -f $SO; echo "Could not copy the driver to memory. Android Auto not started."; return 1; fi
    rm -f /tmp/wlaa.ready /tmp/wlaa.off /tmp/wlaa.session /tmp/wlaa.active /tmp/wlaa.phone
    : > /tmp/wlaa.loaded
    if ! mount -T io-usb -o "ioport=0,irq=0,apif=$AP_IF,apport=$AP_PORT" $SO $USB_NODE; then
        rm -f /tmp/wlaa.loaded; echo "The USB system did not take the driver. Android Auto not started."; return 1
    fi
    n=0
    while [ ! -f /tmp/wlaa.ready ] && [ $n -lt 8 ]; do sleep 1; n=$((n+1)); done
    if [ -f /tmp/wlaa.ready ]; then
        echo "Android Auto: started. Unplug the phone; leave it unlocked, Bluetooth and Wi-Fi on."
        echo "FIRST TIME: wait a minute, then open the App menu on the unit"
        echo "and pick 'Android Auto wireless'. Later it starts by itself."
    else
        echo "Android Auto: loaded, but not listening yet. See Status."
    fi
    return 0
}
start_cp()
{
    if [ -f $A/cp/start.sh ]; then       # step 2 is on this unit: the picture
        if [ -f /tmp/wcp.started ]; then
            echo "CarPlay: `cat /tmp/wcp.status 2>/dev/null`"
            if grep -q '^57342' /tmp/wcp.ready 2>/dev/null; then return 0; fi         # it runs: waiting, with an iPhone, or an Android phone has the car
            if [ -f /tmp/wcp.stop ] && [ ! -f $A/aa_off ]; then LATER=1; return 0; fi  # stopped by hand: Android Auto is back all the same
            return 1
        fi
        : > /tmp/wcp.started
        CPR=`sh $A/cp/start.sh < /dev/null 2>/dev/null`; CPS=$?
        echo "CarPlay (picture test): $CPR"
        if [ ! -f /ramdisk/wlcp/airplayd.run ]; then rm -f /tmp/wcp.started; fi     # refused before anything ran: may be tried again
        return $CPS
    fi
    if [ ! -f $A/wcp_bt ]; then echo "CarPlay: helper missing, install again."; return 1; fi
    if [ -f /tmp/wcp.started ]; then
        if [ -f /tmp/wcp.ready ]; then echo 57342 > /tmp/wcp.ready; echo "CarPlay: running."; return 0; fi
        echo "CarPlay: `cat /tmp/wcp.status 2>/dev/null`"; return 1
    fi
    : > /tmp/wcp.started
    rm -f /tmp/wcp.ready /tmp/wcp.status
    $A/wcp_bt < /dev/null > /dev/null 2>&1 &
    n=0
    while [ ! -f /tmp/wcp.status ] && [ $n -lt 8 ]; do sleep 1; n=$((n+1)); done
    echo "CarPlay (step 1, no picture yet): `cat /tmp/wcp.status 2>/dev/null || echo no answer yet`"
    if [ -f /tmp/wcp.ready ]; then return 0; fi
    return 1
}
RC=0; LATER=
hotspot
if [ ! -f $A/aa_off ]; then
    if ! start_aa; then RC=1; fi
fi
wifi_helper              # before CarPlay, which may wait a minute for the car's Bluetooth
if [ -f $A/cp_on ]; then
    if ! start_cp; then RC=1; fi
fi
echo "The car's own Wi-Fi: `cat /tmp/wlaa.wifi_mode 2>/dev/null`"
if [ -f $A/page.sh ]; then sh $A/page.sh; fi
if [ $RC -ne 0 ]; then echo "Not everything started: see Status in the green menu."
elif [ -n "$LATER" ]; then echo "Android Auto is on again. CarPlay: after the unit's next restart."
else echo "Running: phone unplugged and unlocked, Bluetooth and Wi-Fi on."; fi
exit $RC
