#!/bin/sh
# Wireless CarPlay's ports in the car's own firewall. The unit's own way: every feature has its line in the
# firewall files in /mnt/system/etc, one file for each way the unit goes online, read when the unit starts.
# Ours is one line more in each: TCP 7510 to 7514, only for devices on the car's own hotspot. It is written by
# install.sh, stays until uninstall.sh, and counts from the next restart of the unit.
#   ports.sh open <folder>  back the files up into <folder>, then add our line to each of them, or to none
#   ports.sh close          take our line out again; everything else in the files stays as it is
#   ports.sh live           has the unit loaded it?
ETC=/mnt/system/etc
MARK="# mib2h-wireless"
PF=/mnt/app/armle/sbin/pfctl
HOST='block in quick on $wlan_if from any to ($wlan_if)'
RULE='pass in quick on $wlan_if proto tcp from any to ($wlan_if) port 7510:7514 keep state allow-opts queue(audio_out, audio_ack)'
WRITABLE=0
finish() { rm -f $ETC/pf*.conf.mib2h-new 2>/dev/null; if [ $WRITABLE -eq 1 ]; then mount -ur /mnt/system 2>/dev/null; fi; }
trap finish EXIT
no() { echo "$*"; exit 1; }
size() { wc -c < "$1" 2>/dev/null | sed 's/ //g'; }
ours() { grep -c "$MARK" "$1" 2>/dev/null; }
# does the firewall's own program accept the file? It only reads it (-n), nothing is loaded
parses() { $PF -nf "$1" > /dev/null 2>&1; }
writable()
{
    if ! mount -uw /mnt/system 2>/dev/null; then no "Cannot remount /mnt/system read-write. The firewall is as it was."; fi
    WRITABLE=1
    FREE=`df -k 2>/dev/null | awk '{ p = $NF; sub(/\/$/, "", p) } p == "/mnt/system" && $4 ~ /^[0-9]+$/ { k = $4 } END { print k + 0 }'`
    if [ $FREE -lt 128 ]; then no "Only $FREE KB free on /mnt/system. The firewall is as it was."; fi
}

case "$1" in
    live)
        $PF -s rules 2>/dev/null | grep 'uap0.*7510:7514' > /dev/null; exit $? ;;
    open)
        N=0; TODO=
        for f in $ETC/pf*.conf; do
            if [ ! -f "$f" ]; then continue; fi
            N=$((N + 1))
            if [ "`awk -v h="$HOST" '{ sub(/[ \t]+$/, "") } $0 == h { n++ } END { print n + 0 }' "$f"`" != 1 ]; then
                no "The car's firewall file $f is not the one we know. The firewall is as it was."
            fi
            if [ "`grep -c '^wlan_if *= *"uap0"' "$f"`" != 1 ]; then no "The hotspot has another name in $f. The firewall is as it was."; fi
            if [ "`awk -v r="$RULE $MARK" '$0 == r { n++ } END { print n + 0 }' "$f"`" != 1 ] || [ "`ours "$f"`" != 1 ]; then TODO="$TODO $f"; fi
        done
        if [ $N -eq 0 ]; then no "The car's firewall files were not found. Nothing changed."; fi
        if [ -z "$TODO" ]; then echo "The firewall has our line already."; exit 0; fi
        if [ -z "$2" ] || ! mkdir -p "$2" 2>/dev/null; then no "No place for the firewall's backup. The firewall is as it was."; fi
        for f in $TODO; do
            b="$2/`basename $f`"
            if [ ! -f "$b" ] && [ "`ours $f`" = 0 ]; then cp $f "$b" 2>/dev/null; fi
            if [ "`ours $f`" = 0 ] && [ "`size "$b"`" != "`size $f`" ]; then rm -f "$b"; no "Could not back up $f. The firewall is as it was."; fi
        done
        writable
        # all new files first, each one checked; only then they take the old ones' places
        for f in $TODO; do
            cp -p $f $f.mib2h-new 2>/dev/null       # keeps its owner and mode
            awk -v h="$HOST" -v r="$RULE" -v m="$MARK" 'index($0, m) { next } { l = $0; sub(/[ \t]+$/, "", l) } l == h { print r " " m } { print }' $f > $f.mib2h-new
            if [ "`ours $f.mib2h-new`" != 1 ] || [ "`grep -v "$MARK" $f.mib2h-new | wc -c | sed 's/ //g'`" != "`grep -v "$MARK" $f | wc -c | sed 's/ //g'`" ]; then
                no "Writing the new firewall file failed. The firewall is as it was."
            fi
            if parses $f && ! parses $f.mib2h-new; then no "The car's firewall program does not accept our line. The firewall is as it was."; fi
        done
        for f in $TODO; do
            if ! mv $f.mib2h-new $f; then no "Could not put $f in place: install again."; fi
        done
        sync
        echo "Firewall: ports 7510 to 7514 open for devices on the car's hotspot, from the next restart until the uninstall." ;;
    close)
        TODO=
        for f in $ETC/pf*.conf; do if [ -f "$f" ] && [ "`ours "$f"`" != 0 ]; then TODO="$TODO $f"; fi; done
        if [ -z "$TODO" ]; then exit 0; fi
        writable
        for f in $TODO; do
            cp -p $f $f.mib2h-new 2>/dev/null
            grep -v "$MARK" $f > $f.mib2h-new
            if [ ! -s $f.mib2h-new ] || [ "`ours $f.mib2h-new`" != 0 ] || [ "`awk -v m="$MARK" '!index($0, m)' $f | wc -c | sed 's/ //g'`" != "`size $f.mib2h-new`" ]; then
                no "Taking our line out of $f failed: it is still there."
            fi
            if ! mv $f.mib2h-new $f; then no "Could not put $f in place: our line is still there."; fi
        done
        sync
        echo "Firewall: our line is gone, from the next restart." ;;
    *) no "open, close or live?" ;;
esac
exit 0
