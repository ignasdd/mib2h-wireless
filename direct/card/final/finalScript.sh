#!/bin/ksh
# Final script of the "Direct" software update package.
# The unit's update process runs it once, after copying the menu screen.
#
# It runs on the RCC processor, which has very few programs: only ksh
# builtins, touch and "on" are used here, as in the MIB2 Toolbox's final
# script. Everything else runs on the multimedia processor (MMX), where the
# installer runs, through final/menu_ready.sh, which also writes
# direct/update_result.txt on the card.

echo FinalScript for HW ${1} on medium ${2}...

VOLUME="${2}"
if [ -z "$VOLUME" ] || [ ! -d "$VOLUME/direct" ]; then
    if [ -d /net/mmx/fs/sda0/direct ]; then
        VOLUME=/net/mmx/fs/sda0
    elif [ -d /net/mmx/fs/sdb0/direct ]; then
        VOLUME=/net/mmx/fs/sdb0
    else
        echo direct folder not found on an SD card.
        touch /tmp/SWDLScript.Result
        exit 0
    fi
fi
# The same card as the multimedia processor sees it (ksh, no sed). The unit
# passes the card with the node's full name, e.g. /net/mmx.mibhigh.net/fs/sda0,
# so everything up to the node name is removed, not just "/net/mmx".
case "$VOLUME" in
    /net/*/*) LOCAL=/${VOLUME#/net/*/} ;;
    *) LOCAL=$VOLUME ;;
esac

# Exactly as the toolbox: make the card writable through its RCC path and
# log there first, so even a failure below leaves a record on the card.
on -f mmx /bin/mount -uw $VOLUME
TRACE=$VOLUME/direct/final_trace.txt
# Appended, so a card used in several cars keeps every run.
{
    echo "==== run"
    echo "FinalScript started: HW=${1} medium=${2} card=$VOLUME mmx-path=$LOCAL"
    echo "pwd=`pwd`"
} >> $TRACE 2>&1
on -f mmx /bin/sh $LOCAL/direct/final/menu_ready.sh $LOCAL "${1}" "${2}" >> $TRACE 2>&1
echo "menu_ready.sh returned $?" >> $TRACE 2>&1
on -f mmx /bin/mount -ur $VOLUME

echo Done.
touch /tmp/SWDLScript.Result
