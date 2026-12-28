#!/bin/sh
# Direct: remove everything. The path goes out of the start-up file first; the library only when nothing names it any more.
D=`dirname "$0"`
D=`cd "$D" && pwd`
mount -uw "`dirname "$D"`" 2>/dev/null
. "$D/lib_app_mount.sh"
. "$D/common.sh"
trap finish EXIT
say "=== Direct uninstall"
if [ -f $LIB ]; then sh "$D/log.sh" > /dev/null; fi
if [ ! -r $JSON ] || ! grep '"gal"' $JSON > /dev/null; then say "NOT REMOVED: the start-up file cannot be read. The library stays."; exit 1; fi
if listed; then
    N=`grep -c "$LIB" $JSON`
    CUT=`echo ":$LIB" | awk '{ print length($0) }'`
    if [ "$N" != 1 ] || ! edit "s|:$LIB\"|\"|" -$CUT || listed; then say "NOT REMOVED: the start-up file still names the library, so the library stays."; exit 1; fi
fi
if ! mount -uw /mnt/app 2>/dev/null; then say "The files are still there: /mnt/app is read-only. Uninstall again."; exit 1; fi
APP_WRITABLE=1
if [ -f $P/devu-wlaa.before ] && [ -f $DRV ] && [ "`size $DRV`" = "`size $P/devu-wlaa.ours`" ]; then
    if ! cp $P/devu-wlaa.before $DRV.new || [ `size $DRV.new` -ne `size $P/devu-wlaa.before` ] || ! chmod 755 $DRV.new || ! mv $DRV.new $DRV; then
        rm -f $DRV.new; say "The earlier virtual phone could not be put back. Uninstall again."; exit 1
    fi
fi
rm -rf $P
rm -f $ESD
sync
say "Removed. RESTART THE UNIT NOW: until then Android Auto may not start."
exit 0
