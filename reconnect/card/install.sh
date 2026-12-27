#!/bin/sh
# Reconnect: install, for MHI2_ER_VWG13_P4521 (MU1367) only.
#   by the card's software update, green menu > Reconnect > 2, or sh <card>/reconn/install.sh
# Adds one Java file and its line in lsd.sh (lsd_jar.sh: new file, checked, then moved into place).
# With a file LOG_ONLY.txt in reconn/ the unit behaves as from the factory and only writes the log.
# The patch changes something only while PATCH_ON is in its folder: that file is written last, and removed first.
#   install.sh menu     only points the green menu screen at this card (after a refused update)
D=`dirname "$0"`
D=`cd "$D" && pwd`
mount -uw "`dirname "$D"`" 2>/dev/null   # the card is read-only when the green menu starts this
. "$D/lib_app_mount.sh"
E=/mnt/app/eso/hmi/engdefs/reconn.esd
N=Reconnect.jar
O=/mnt/ota/mib2h_reconnect
L=/mnt/app/eso/hmi/lsd
LSD_SIZE=55840541
say() { echo "$*"; echo "$*" >> "$D/install.log"; }
trap app_mount_finish EXIT
size() { if [ -f "$1" ]; then ls -l "$1" | awk '{ print $5 }'; fi; }
menu()
{
    mount -uw /mnt/app 2>/dev/null || return 1
    APP_WRITABLE=1
    sed "s|\"/fs/sda0/reconn/|\"$D/|" "$D/GEM/reconn.esd" > $E.new || return 1
    if [ ! -s $E.new ]; then return 1; fi
    mv $E.new $E && grep "\"$D/log.sh\"" $E > /dev/null
}
if [ "${1:-}" = menu ]; then menu; exit; fi
say "=== Reconnect install"
TRAIN=
for f in /net/rcc/dev/shmem/version.txt /dev/shmem/version.txt; do
    if [ -f "$f" ]; then
        TRAIN=`grep "Current train" "$f" | sed 's/Current train = //' | sed -e 's|["'"'"']||g' | sed 's/\r//'`
        break
    fi
done
case "$TRAIN" in
    MHI2_ER_VWG13_P4521|MHI2_ER_VWG13_P4521_*) ;;
    *) say "Not made for ${TRAIN:-this unit}. Nothing changed."; exit 1 ;;
esac
for f in $N lsd_jar.sh lib_app_mount.sh log.sh uninstall.sh GEM/reconn.esd; do
    if [ ! -f "$D/$f" ]; then say "Missing $D/$f. Nothing changed."; exit 1; fi
done
if [ ! -r "$D/$N" ]; then say "$D/$N cannot be read. Copy the card again. Nothing changed."; exit 1; fi
# the size package.sh wrote down: an empty or cut-off copy on the card is not installed
WANT=`cat "$D/JAR_SIZE" 2>/dev/null`; HAVE=`size "$D/$N"`
if [ -z "$WANT" ] || [ "$HAVE" != "$WANT" ]; then say "$N on the card is ${HAVE:-?} bytes, not ${WANT:-?}. Copy the card again. Nothing changed."; exit 1; fi
SZ=`ls -l /ifs/lsd.jxe 2>/dev/null | awk '{ print $5 }'`
if [ "$SZ" != "$LSD_SIZE" ]; then say "The menu software is ${SZ:-?} bytes, not the $LSD_SIZE of this train. Nothing changed."; exit 1; fi
for p in /mnt/app /mnt/ota; do
    FREE=`free_kb $p`
    if [ -z "$FREE" ] || [ "$FREE" -lt 1024 ]; then say "Only ${FREE:-?} KB free on $p (1024 needed). Nothing changed."; exit 1; fi
done
# A damaged launcher can make "loaded" fail even on a reinstall. Keep its recovery files.
if [ ! -r $L/lsd.sh ] || ! grep '^\$J9 ' $L/lsd.sh > /dev/null; then
    say "NOT INSTALLED: $L/lsd.sh is missing or damaged. Nothing changed."
    exit 1
fi
FIRST=1
if sh "$D/lsd_jar.sh" loaded $N > /dev/null 2>&1; then FIRST=0; fi
# what was there before this run is not this run's to take away, whatever "loaded" says
HADJAR=0; HADCOPY=0; HADLOG=0
if [ -f $L/jars/$N ]; then HADJAR=1; fi
if [ -f $L/lsd.sh.before_Reconnect ]; then HADCOPY=1; fi
if [ -d $O ]; then HADLOG=1; fi
# a jar left from before of this card's size: lsd_jar.sh tells builds apart by their size only and would not copy over it
SAME=0
if [ $HADJAR -eq 1 ]; then
    WAS=`size $L/jars/$N`
    if [ -z "$WAS" ]; then say "NOT INSTALLED: the size of $L/jars/$N cannot be read. Nothing changed."; exit 1; fi
    if [ "$WAS" = "$HAVE" ]; then SAME=1; fi
fi
if ! mkdir -p $O 2>/dev/null || ! can_write $O; then say "No place for the log. Nothing changed."; exit 1; fi
LOGONLY=
for f in "$D"/LOG_ONLY*; do if [ -f "$f" ]; then LOGONLY=1; fi; done
if [ -n "$LOGONLY" ]; then rm -f $O/PATCH_ON; fi
# lsd_jar.sh tells builds apart by their size only: one of the same size is always copied
if [ $FIRST -eq 0 ] && [ "`size $L/jars/$N`" = "$HAVE" ]; then
    if ! mount -uw /mnt/app 2>/dev/null; then say "NOT INSTALLED: /mnt/app is read-only. The earlier build stays."; exit 1; fi
    APP_WRITABLE=1
    if ! cp "$D/$N" $L/jars/$N.new || [ "`size $L/jars/$N.new`" != "$HAVE" ] || ! mv $L/jars/$N.new $L/jars/$N; then
        rm -f $L/jars/$N.new
        say "NOT INSTALLED: could not replace $N. The earlier build stays."
        exit 1
    fi
fi
if ! sh "$D/lsd_jar.sh" add $N "$D/$N" > "$D/lsd_jar.log" 2>&1 || ! sh "$D/lsd_jar.sh" loaded $N; then
    say "NOT INSTALLED: `sed -n '$p' "$D/lsd_jar.log"`"
    # nothing of a failed first install stays behind, while lsd.sh does not name the jar
    # asked without the helper too, which may be the part that fails: 1 = lsd.sh has lines and none names the jar
    awk -v n="/lsd/jars/$N" 'index($0, n) { f = 1; exit } END { exit f ? 0 : (NR ? 1 : 2) }' $L/lsd.sh > /dev/null 2>&1; NAMED=$?
    if [ $FIRST -eq 1 ] && [ $NAMED -eq 1 ] && ! sh "$D/lsd_jar.sh" loaded $N > /dev/null 2>&1 && mount -uw /mnt/app 2>/dev/null; then
        APP_WRITABLE=1
        if [ $HADJAR -eq 0 ]; then rm -f $L/jars/$N; fi
        if [ $HADCOPY -eq 0 ]; then rm -f $L/lsd.sh.before_Reconnect; fi
        rm -f $L/jars/$N.new $L/lsd.sh.jar_new
        if [ $HADLOG -eq 0 ]; then rm -rf $O; fi
    fi
    exit 1
fi
# lsd_jar.sh did not copy over the jar of the same size left from before: done here, now that lsd.sh is accepted
if [ $FIRST -eq 1 ] && [ $SAME -eq 1 ]; then
    if ! mount -uw /mnt/app 2>/dev/null; then say "NOT INSTALLED: /mnt/app is read-only. The earlier build stays."; exit 1; fi
    APP_WRITABLE=1
    if ! cp "$D/$N" $L/jars/$N.new || [ "`size $L/jars/$N.new`" != "$HAVE" ] || ! mv $L/jars/$N.new $L/jars/$N; then
        rm -f $L/jars/$N.new; say "NOT INSTALLED: could not replace $N. The earlier build stays."; exit 1
    fi
fi
rm -f $O/LOG_ONLY $L/jars/$N.before_update      # the first card's mode file; the build before this one
if [ -n "$LOGONLY" ]; then MODE="log only, the unit behaves as from the factory"
elif : > $O/PATCH_ON && [ -f $O/PATCH_ON ]; then MODE="patch and log"
else MODE="ONLY THE LOG, because the patch could not be switched on"; fi
if menu; then say "RECONNECT_OK: $MODE. It works after the unit has restarted."
else say "INSTALLED, BUT WITHOUT ITS GREEN MENU SCREEN: $MODE. Run the update again."; fi
sync
