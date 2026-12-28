#!/bin/sh
# Direct <-> virtual USB phone. Counts from the next start of Android Auto, no restart of the unit.
D=`dirname "$0"`
D=`cd "$D" && pwd`
. "$D/lib_app_mount.sh"
. "$D/common.sh"
trap finish EXIT
if [ ! -f $LIB ]; then echo "Not installed."; exit 1; fi
if ! mount -uw /mnt/app 2>/dev/null; then echo "NOT CHANGED: /mnt/app is read-only."; exit 1; fi
APP_WRITABLE=1
if [ -f $P/on ]; then rm -f $P/on; else : > $P/on; fi
sync
if [ -f $P/on ]; then echo "Now: DIRECT."; else echo "Now: VIRTUAL USB PHONE, as before."; fi
echo "It counts from the next connection: switch Bluetooth on the phone off and on."
