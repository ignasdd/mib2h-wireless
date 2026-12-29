#!/bin/sh
# Wireless Android Auto test (aabt). Installed as
# /mnt/app/eso/bin/apps/btstack by aabt/install.sh; the factory program is
# btstack.aabt-factory beside it. Only the FIRST btstack start of each boot
# gets the test library: any restart in the same boot (a crash, the
# launcher's Bluetooth reset) runs the factory program untouched. Also
# untouched: the off switch, the safety net's stop, a missing library, a factory file of another size.
F=/mnt/app/eso/bin/apps/btstack.aabt-factory
L=/mnt/app/eso/aabt/libaabt_probe.so
if [ -f /tmp/aabt.started ] || [ -f /mnt/app/eso/aabt/off ] || [ -f /mnt/ota/mib2h/failed ] || [ ! -f "$L" ]; then
    exec "$F" "$@"
fi
: > /tmp/aabt.started
SIZE=
if [ -f /mnt/app/eso/aabt/unit.conf ]; then SIZE=`sed -n 's/^BTSTACK_SIZE=//p' /mnt/app/eso/aabt/unit.conf`; fi
SZ=`wc -c < "$F" 2>/dev/null | sed 's/ //g'`
if [ -z "$SIZE" ] || [ "$SZ" != "$SIZE" ]; then
    exec "$F" "$@"
fi
# Start by itself (opt-in). Double background: it is nobody's child afterwards.
BOOT=0
for f in autostart hotspot_channel hotspot_width; do if [ -f /mnt/app/eso/aabt/$f ]; then BOOT=1; fi; done
if [ $BOOT -eq 1 ] && [ -f /mnt/app/eso/aabt/boot.sh ]; then
    ( sh /mnt/app/eso/aabt/boot.sh < /dev/null > /dev/null 2>&1 & )
fi
# What the settings page shows of us is in memory: written anew at every start.
if [ -f /mnt/app/eso/aabt/page.sh ]; then
    ( sh /mnt/app/eso/aabt/page.sh < /dev/null > /dev/null 2>&1 & )
fi
AABT_ON=1
export AABT_ON
if [ -n "$LD_PRELOAD" ]; then LD_PRELOAD="$L:$LD_PRELOAD"; else LD_PRELOAD="$L"; fi
export LD_PRELOAD
exec "$F" "$@"
