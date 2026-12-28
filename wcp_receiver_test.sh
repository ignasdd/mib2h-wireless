#!/bin/bash
# Host test: our Bluetooth bridge in front of the real wlcpd (see wcp_receiver_test.c).
#   wcp_receiver_test.sh <copy of chrzanowy/mhi2-wireless-carplay> <work folder>
# Meant for a Linux container without network and with a /ramdisk of its own; the settings are the ones card/cp/start.sh writes.
set -eu
cd "$(dirname "$0")"; SRC=$1; O=$2; D=$O/d; GATE=/ramdisk/wlcp/receiver-ready
mkdir -p "$O/iap" "$D" /ramdisk/wlcp      # wlcpd's own fixed places, as on the unit
cp -r "$SRC/." "$O/src"; chmod -R u+w "$O/src"
( cd "$O/src/wlcpd" && make clean > /dev/null && make app_host CC="${CC:-cc} -D_GNU_SOURCE -Wno-error" LDLIBS=-lpthread ) > "$O/make.log" 2>&1 || { tail -20 "$O/make.log"; exit 1; }
for s in iap2_link iap2_msg iap2_auth iap2_ident; do cc -g -O1 -D_GNU_SOURCE -Iiap2 -c iap2/$s.c -o "$O/iap/$s.o"; done
cc -g -O1 -D_GNU_SOURCE -Wall -Wextra -Wno-pointer-to-int-cast -Iiap2 -DWLAA_DIR="\"$D\"" -DAP_CFG="\"$D/cfg\"" -DAP_KEY="\"$D/key\"" \
    -DUAPUTL="\"$D/uap\"" -DIAP2_CFG="\"$D/iap2.cfg\"" -o "$O/t" wcp_receiver_test.c "$O"/iap/*.o -lpthread
# the settings block of start.sh, with made-up values
PK=00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff
sed -n '/^who() /p; /^{   who; echo "model = MIB2H"; echo "manufacturer = mib2h-wireless"$/,/^} > \$R\/wlcpd.conf/p' card/cp/start.sh > "$O/conf.sh"
( R=$D; K=$D; ID=02:11:22:33:44:77; BT=00:11:22:33:44:66; SSID="My Car"; KEY=secret88; CH=6; AP_IF=uap0; . "$O/conf.sh" )
grep -q '^start_port = 7510$' "$D/wlcpd.conf"
sed -e 's/^start_ip = auto/start_ip = 192.168.1.1/' -e '/^start_ip_interface/d' "$D/wlcpd.conf" > "$D/w.conf"      # no uap0 here
printf '%s\n' $PK > "$D/pk.hex"; : > $GATE
"$O/src/wlcpd/app_host" -c "$D/w.conf" > "$O/daemon.out" 2>&1 & W=$!
trap 'kill $W 2>/dev/null || :' EXIT
sleep 1
rc=0; "$O/t" 57342 $GATE $PK || rc=$?
kill -0 $W || { echo "wlcpd ended"; rc=1; }
if grep -l "secret88" "$D"/*.log "$O/daemon.out" 2>/dev/null; then echo "the password is in a log"; rc=1; fi
[ $rc = 0 ] || for f in "$D"/*.log "$O/daemon.out"; do echo "-- $f"; tail -n 40 "$f"; done
exit $rc
