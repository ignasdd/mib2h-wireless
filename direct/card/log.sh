#!/bin/sh
# Shows which way is in use and copies the logs of this start of the unit to the card. They hold no phone data.
D=`dirname "$0"`
D=`cd "$D" && pwd`
mount -uw "`dirname "$D"`" 2>/dev/null
. "$D/lib_app_mount.sh"
. "$D/common.sh"
if [ ! -f $LIB ]; then echo "Not installed."; exit 1; fi
if [ -f $P/on ]; then echo "Chosen: DIRECT"; else echo "Chosen: VIRTUAL USB PHONE"; fi
if listed; then :; else echo "NOT ACTIVE: the start-up file was put back (cluster map installed again?). Use Install again."; fi
if [ "`size $DRV`" != "`size $P/devu-wlaa.ours`" ]; then echo "NOT ACTIVE: Wireless was installed again. Use Install again."; fi
OUT=$D/direct_log
{
    echo "==== chosen: `if [ -f $P/on ]; then echo direct; else echo usb; fi`"
    for f in /tmp/wlaa_direct.log /tmp/wlaa.log; do echo "== $f"; if [ -f $f ]; then cat $f; fi; done
} > "$OUT.new" 2>/dev/null
if [ -s "$OUT.new" ]; then
    if [ -f "$OUT.txt" ]; then mv "$OUT.txt" "${OUT}_before.txt"; fi
    mv "$OUT.new" "$OUT.txt"; sync; echo "Saved: direct/direct_log.txt on the card"
else rm -f "$OUT.new"; echo "THE LOG WAS NOT SAVED: the card is full or read-only."; fi
grep -e "DIRECT:" -e "USB:" -e "unplugged:" -e "over USB" -e "direct way" /tmp/wlaa.log 2>/dev/null | sed -n '$p'
tail -3 /tmp/wlaa_direct.log 2>/dev/null
exit 0
