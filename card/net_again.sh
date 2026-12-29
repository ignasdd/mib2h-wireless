#!/bin/sh
# Green menu: the safety net left the added parts out, because the menu did not come up with them. Load them again.
N=/mnt/app/eso/mib2h/safety_net.sh
if [ -f $N ]; then sh $N again; else echo "The safety net is not on this unit: install again."; fi
exit 0
