#!/bin/sh
# Wireless Android Auto test: uninstall. Puts the factory btstack back and
# removes the test files and the green-menu screen.
D=`dirname "$0"`
D=`cd "$D" && pwd`
mount -uw "`dirname "$D"`" 2>/dev/null   # the card is read-only when the green menu starts this
. "$D/lib_app_mount.sh"
# This train's sizes: from the unit, else from the card.
CONF=/mnt/app/eso/aabt/unit.conf
if [ ! -f $CONF ]; then
    . "$D/unit_conf.sh"
    if [ -z "$CONF" ]; then unit_ask; fi
fi
BTSTACK_SIZE=
if [ -n "$CONF" ]; then . "$CONF"; fi
B=/mnt/app/eso/bin/apps/btstack
FAC=$B.aabt-factory
LOG="$D/install.log"
say() { echo "$*"; echo "$*" >> "$LOG"; }
finish() { app_mount_finish; }
trap finish EXIT
say "=== aabt uninstall"
if [ -z "$BTSTACK_SIZE" ]; then say "Not a supported unit. Nothing changed."; exit 1; fi
# The direct way first: its library stays when the start-up file still names it, and does nothing without the rest.
DIRECT_LEFT=0
if [ -d /mnt/app/eso/lib/mib2h_direct ] && [ -f "$D/direct/uninstall.sh" ]; then
    if sh "$D/direct/uninstall.sh" > /dev/null 2>&1; then say "Direct way removed."; else DIRECT_LEFT=1; fi
fi
if [ -f /tmp/wlaa.loaded ]; then : > /tmp/wlaa.off; fi
if [ -f /tmp/wcp.ready ]; then echo 0 > /tmp/wcp.ready; fi
if [ -f /ramdisk/wlcp/airplayd.run ]; then : > /tmp/wcp.stop; sleep 3; fi
rm -rf /ramdisk/wlcp
if [ -f /tmp/wlaa.wifi_helper ]; then    # it puts the car's own Wi-Fi back, then ends
    echo end > /tmp/wlaa.wifi_mode; sleep 4; rm -f /tmp/wlaa.wifi_helper
fi
SZ=`wc -c < "$B" 2>/dev/null | sed 's/ //g'`
SRC=
if [ "$SZ" = "$BTSTACK_SIZE" ]; then say "btstack is already the factory program."
elif [ -f "$FAC" ]; then SRC=$FAC
elif [ -f "$D/backup/btstack.$TRAIN" ]; then SRC="$D/backup/btstack.$TRAIN"
elif [ -f "$D/backup/btstack" ]; then      # a card from before there was one per train
     SRC="$D/backup/btstack"
else say "No factory btstack found, on the unit or on this card. Nothing changed."; exit 1; fi
if ! mount -uw "$APP_MOUNT" 2>/dev/null; then say "Cannot remount $APP_MOUNT read-write. Nothing changed."; exit 1; fi
APP_WRITABLE=1
if [ -n "$SRC" ]; then
    S2=`wc -c < "$SRC" 2>/dev/null | sed 's/ //g'`
    if [ "$S2" != "$BTSTACK_SIZE" ]; then say "$SRC is $S2 bytes, not the factory program. btstack left as it is."; exit 1; fi
    cp -p "$SRC" "$B.aabt-new" 2>/dev/null
    S3=`wc -c < "$B.aabt-new" 2>/dev/null | sed 's/ //g'`
    if [ "$S3" != "$BTSTACK_SIZE" ]; then rm -f "$B.aabt-new"; say "Copy failed. btstack left as it is."; exit 1; fi
    chmod 777 "$B.aabt-new"      # as the factory has it
    mv "$B.aabt-new" "$B" || { say "Rename failed. btstack left as it is."; exit 1; }
    say "Factory btstack back in place."
fi
sync
# CarPlay's part in the menu software. Our folder stays when it can't be taken out: nothing may point at a missing file.
if ! sh "$D/cp/menu.sh" off; then say "CarPlay's menu part is still there. Restart the unit and uninstall again."; exit 1; fi
if ! mount -uw "$APP_MOUNT" 2>/dev/null; then say "Cannot remount $APP_MOUNT read-write. Uninstall again."; exit 1; fi
A=/mnt/app/eso/aabt
if [ -f $A/channel_before ] && [ -f $A/wlaa_hotspot ]; then      # the hotspot channel the unit had before
    CH=`cat $A/channel_before`
    rm -f $A/hotspot_channel $A/hotspot_width
    if $A/wlaa_hotspot channel "$CH" < /dev/null 2>/dev/null; then say "Hotspot channel back to $CH (0 = automatic)."
    else say "HOTSPOT CHANNEL NOT PUT BACK: it was $CH. Green menu, WLAN Adaptation, Channel."; fi
fi
PORTS_LEFT=0
if ! sh "$D/cp/ports.sh" close > /tmp/wcp.ports 2>&1; then PORTS_LEFT=1; fi
if [ -s /tmp/wcp.ports ]; then say "`cat /tmp/wcp.ports`"; fi
PAGE_LEFT=0
if ! sh "$D/settings_page.sh" drop; then PAGE_LEFT=1; fi
# The safety net last, when nothing of ours is in the menu software any more. It stays while another project uses it.
NET_LEFT=0
if [ -f "$D/cp/lsd_jar.sh" ] && [ $PAGE_LEFT -eq 0 ]; then
    if ! sh "$D/cp/lsd_jar.sh" net off wireless > /tmp/wcp.net 2>&1; then NET_LEFT=1; fi
    say "`sed -n '$p' /tmp/wcp.net`"; rm -f /tmp/wcp.net
fi
if ! mount -uw "$APP_MOUNT" 2>/dev/null; then say "Cannot remount $APP_MOUNT read-write. Uninstall again."; exit 1; fi
rm -f "$FAC"
rm -rf /mnt/app/eso/aabt /mnt/ota/aabt
rm -f /mnt/app/eso/hmi/engdefs/aabt.esd /mnt/app/eso/hmi/lsd/mibsettings/apps/mib2h-wireless.* /tmp/wlaa.page
sync
if [ $PAGE_LEFT -eq 1 ]; then say "THE SETTINGS PAGE IS STILL THERE: uninstall again with the card it came from. The rest is removed."; exit 1; fi
if [ $DIRECT_LEFT -eq 1 ]; then say "THE DIRECT WAY IS STILL THERE: uninstall again with this card. The rest is removed."; fi
if [ $PORTS_LEFT -eq 1 ]; then say "OUR LINE IS STILL IN THE CAR'S FIREWALL: restart the unit and uninstall again. The rest is removed."; fi
if [ $NET_LEFT -eq 1 ]; then say "THE SAFETY NET'S LINES ARE STILL IN lsd.sh: they do no harm. Uninstall again with this card. The rest is removed."; fi
if [ $DIRECT_LEFT$PORTS_LEFT$NET_LEFT != 000 ]; then exit 1; fi
say "Test removed. Restart the unit. The backup stays on the card: $D/backup/btstack"
exit 0
