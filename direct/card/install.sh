#!/bin/sh
# Wireless Android Auto, the direct way: install, for MHI2_ER_VWG13_P4521 only (first car test).
#   by the card's software update, green menu > Direct > 3, or sh <card>/direct/install.sh
# Needs Wireless and the cluster map on the unit. Checks first, saves the start-up file, then:
#   1. our library in a folder of its own  2. the new virtual phone  3. last, one path in the start-up file
D=`dirname "$0"`
D=`cd "$D" && pwd`
mount -uw "`dirname "$D"`" 2>/dev/null   # the card is read-only when the green menu starts this
. "$D/lib_app_mount.sh"
. "$D/common.sh"
trap finish EXIT
say "=== Direct install"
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
. "$D/SIZES"
if [ "`size "$D/libwlaa_direct.so"`" != "$LIB_SIZE" ] || [ "`size "$D/devu-wlaa.so"`" != "$DRV_SIZE" ]; then say "The card is not complete. Copy it again. Nothing changed."; exit 1; fi
if [ ! -f $DRV ]; then say "Wireless is not installed on this unit. Nothing changed."; exit 1; fi
if [ ! -f $LINT ] || ! lint $JSON; then say "The start-up file cannot be checked. Nothing changed."; exit 1; fi
if ! listed; then
    N=`grep -c "\"LD_PRELOAD=$MAP\"" $JSON`
    if [ "$N" != 1 ]; then say "The cluster map is not in the start-up file as expected ($N). Install it first. Nothing changed."; exit 1; fi
fi
for m in /mnt/app $SYS; do
    FREE=`free_kb $m`
    if [ -z "$FREE" ] || [ "$FREE" -lt 128 ]; then say "Only ${FREE:-?} KB free on $m (128 needed). Nothing changed."; exit 1; fi
done
# Does this unit load two libraries named in one entry? Tried with two copies, on a program that only reads.
rm -f /tmp/wd_a.so /tmp/wd_b.so
cp "$D/libwlaa_direct.so" /tmp/wd_a.so; cp "$D/libwlaa_direct.so" /tmp/wd_b.so
N=`LD_LIBRARY_PATH=$LINT_PATH WLAA_DIRECT_CHECK=1 LD_PRELOAD=/tmp/wd_a.so:/tmp/wd_b.so $LINT --file $JSON 2>/dev/null | grep -c "wlaa_direct loaded"`
rm -f /tmp/wd_a.so /tmp/wd_b.so
if [ "$N" != 2 ]; then say "This unit loaded $N of 2 libraries. Nothing changed."; exit 1; fi
say "Two libraries in one entry: works on this unit."
mkdir -p "$D/backup"
if ! listed; then
    if ! cp $JSON "$D/backup/smartphone_integrator.json" || [ `size "$D/backup/smartphone_integrator.json"` -ne `size $JSON` ]; then say "No backup on the card. Nothing changed."; exit 1; fi
fi
if ! mount -uw /mnt/app 2>/dev/null; then say "/mnt/app is read-only. Nothing changed."; exit 1; fi
APP_WRITABLE=1
FIRST=0
if [ ! -f $LIB ]; then FIRST=1; fi
# A failed first install takes its own files away again, unless the start-up file already names them.
undo()
{
    if [ $FIRST -eq 1 ] && ! listed; then
        if [ -f $P/devu-wlaa.before ]; then cp $P/devu-wlaa.before $DRV.new; chmod 755 $DRV.new; mv $DRV.new $DRV; fi
        rm -rf $P; rm -f $ESD
    fi
    sync
}
put() { cp "$1" $2.new 2>/dev/null && [ "`size $2.new`" = "`size "$1"`" ] && chmod 755 $2.new && mv $2.new $2; }
if ! mkdir -p $P || ! can_write $P; then say "No place for the library. Nothing changed."; undo; exit 1; fi
if [ ! -f $P/devu-wlaa.before ] || [ "`size $DRV`" != "`size $P/devu-wlaa.ours`" ]; then
    if ! put $DRV $P/devu-wlaa.before; then say "NOT INSTALLED: no copy of the virtual phone."; undo; exit 1; fi
fi
if ! put "$D/devu-wlaa.so" $P/devu-wlaa.ours || ! put "$D/libwlaa_direct.so" $LIB || ! put "$D/devu-wlaa.so" $DRV; then say "NOT INSTALLED: a copy failed."; undo; exit 1; fi
if [ $FIRST -eq 1 ]; then : > $P/on; fi
sed "s|\"/fs/sda0/direct/|\"$D/|" "$D/GEM/direct.esd" > $ESD.new && mv $ESD.new $ESD || say "Green-menu screen not added."
sync
if ! listed; then
    ADD=`echo ":$LIB" | awk '{ print length($0) }'`
    if ! edit "s|\"LD_PRELOAD=$MAP\"|\"LD_PRELOAD=$MAP:$LIB\"|" $ADD || ! listed; then say "NOT INSTALLED: the start-up file was not changed."; undo; exit 1; fi
fi
say "Installed. The way is: `if [ -f $P/on ]; then echo direct; else echo virtual USB phone; fi`. Restart the unit."
exit 0
