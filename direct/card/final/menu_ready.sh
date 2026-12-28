#!/bin/sh
# Run by final/finalScript.sh after the update:  menu_ready.sh <card path> <HW> <medium>
# Installs, or, with a file named UNINSTALL in direct/, removes. Result: direct/update_result.txt.
PATH=/proc/boot:/bin:/usr/bin:/usr/sbin:/sbin:/mnt/app/armle/bin:/mnt/app/armle/sbin:/mnt/app/armle/usr/bin:/mnt/app/armle/usr/sbin:$PATH
export PATH
CARD=$1
D=$CARD/direct
# Switched off, so the update doesn't start again at the restart.
if [ -f "$CARD/Swdlautorun.txt" ]; then mv "$CARD/Swdlautorun.txt" "$CARD/_Swdlautorun.txt"; fi
UN=
for f in "$D"/UNINSTALL*; do if [ -f "$f" ]; then UN=1; fi; done
{
    if [ -n "$UN" ]; then sh "$D/uninstall.sh"
    elif sh "$D/install.sh"; then echo "Installed."
    else
        echo "NOT INSTALLED. See above."
        # an earlier install keeps its screen; without one nothing stays
        if [ ! -f /mnt/app/eso/lib/mib2h_direct/libwlaa_direct.so ]; then rm -f /mnt/app/eso/hmi/engdefs/direct.esd; fi
    fi
} > "$D/update_result.txt" 2>&1
exit 0
