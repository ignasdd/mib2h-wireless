# Read by the other scripts: names, and the edit of the start-up file.
P=/mnt/app/eso/lib/mib2h_direct
LIB=$P/libwlaa_direct.so
DRV=/mnt/app/eso/aabt/devu-wlaa.so
SYS=/mnt/system
JSON=$SYS/etc/eso/production/smartphone_integrator.json
MAP=/eso/lib/gal_dualscreen/libgal_hook.so
ESD=/mnt/app/eso/hmi/engdefs/direct.esd
LINT=/mnt/app/eso/bin/jsonlint
LINT_PATH=/proc/boot:/lib:/lib/dll:/usr/lib:/mnt/app/root/lib-target:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/lib/dll:/mnt/app/armle/usr/lib:/eso/lib:/mnt/app/eso/lib
SYS_WRITABLE=0
say() { echo "$*"; echo "$*" >> "$D/install.log"; }
size() { if [ -f "$1" ]; then ls -l "$1" | awk '{ print $5 }'; else echo 0; fi; }
finish()
{
    if [ $SYS_WRITABLE -eq 1 ]; then mount -ur $SYS 2>/dev/null || echo "WARNING: $SYS is still writable. Restart the unit."; fi
    SYS_WRITABLE=0
    app_mount_finish
}
lint() { LD_LIBRARY_PATH=$LINT_PATH $LINT --file "$1" > /dev/null 2>&1; }
listed() { grep "$LIB" $JSON > /dev/null 2>&1; }      # is our library in the start-up file?
# edit <sed program> <expected change in bytes>: a new file beside it, checked, then moved into place.
edit()
{
    if ! mount -uw $SYS 2>/dev/null; then say "$SYS cannot be written."; return 1; fi
    SYS_WRITABLE=1
    if ! cp -p $JSON $JSON.mib2h-new 2>/dev/null || ! sed "$1" $JSON > $JSON.mib2h-new; then rm -f $JSON.mib2h-new; say "The start-up file could not be copied."; return 1; fi
    if [ `size $JSON.mib2h-new` -ne $((`size $JSON` + $2)) ] || ! lint $JSON.mib2h-new; then rm -f $JSON.mib2h-new; say "The new start-up file failed its check."; return 1; fi
    if ! mv $JSON.mib2h-new $JSON; then rm -f $JSON.mib2h-new; say "The start-up file could not be replaced."; return 1; fi
    sync
    return 0
}
