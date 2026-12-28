#!/bin/sh
# Card test in the unit simulator image: docker run ... -v <card>:/card:ro -v <the unit's start-up file>:/json:ro -v .../direct:/r:ro mib-unit-sim:3 sh /r/card_test.sh
# It replaces system files: only ever inside the container.
if [ ! -f /.dockerenv ] || [ ! -d /simtools ] || [ ! -d /card/direct ]; then echo "only in the simulator container"; exit 2; fi
T=/simtools; PASS=0; FAIL=0
ok() { if [ "$1" = 0 ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); echo "FAIL: $2"; fi; }
no() { if [ "$1" = 0 ]; then ok 1 "$2"; else ok 0; fi; }
snap() { find /mnt/app /mnt/system -type f | $T/sort | while read f; do $T/md5sum "$f"; done; }
J=/mnt/system/etc/eso/production/smartphone_integrator.json; A=/mnt/app/eso/aabt; P=/mnt/app/eso/lib/mib2h_direct; LIB=$P/libwlaa_direct.so
for p in mount sync; do rm -f /bin/$p; { echo '#!/bin/sh'; echo 'exit 0'; } > /bin/$p; chmod 755 /bin/$p; done
{ echo '#!/bin/sh'; echo 'for a in "$@"; do if [ -f "/tmp/ro`echo $a | sed s,/,_,g`" ]; then exit 1; fi; done; exit 0'; } > /bin/mount
rm -f /bin/df; { echo '#!/bin/sh'; echo 'echo "/dev/a 1404880 912191 `cat /tmp/free 2>/dev/null || echo 492689` 65% /mnt/app/"'; echo 'echo "/dev/b 4000 3428 `cat /tmp/free_sys 2>/dev/null || echo 572` 86% /mnt/system/"'; } > /bin/df; chmod 755 /bin/df
unit()
{
    rm -rf /mnt/app /mnt/system /fs /tmp/free* /tmp/ro* /tmp/sim* /tmp/wlaa*
    CARD=${1:-/fs/sda0}; D=$CARD/direct
    mkdir -p $A /mnt/app/eso/bin /mnt/app/eso/lib /mnt/app/eso/hmi/engdefs /mnt/system/etc/eso/production /net/rcc/dev/shmem $CARD
    cp -R /card/. $CARD/
    # the start-up file as the cluster map leaves it
    sed 's|"envs":\["LD_LIBRARY_PATH=/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/graphics|"envs":["LD_PRELOAD=/eso/lib/gal_dualscreen/libgal_hook.so", "GAL_DUALSCREEN_ENABLE=1", "LD_LIBRARY_PATH=/eso/lib:/mnt/app/usr/lib:/mnt/app/armle/lib:/mnt/app/armle/graphics|' /json > $J
    echo "the earlier virtual phone" > $A/devu-wlaa.so; echo "TRAIN=x" > $A/unit.conf
    # stands in for the unit's checker: says so when a library is loaded into it, refuses an unbalanced file
    { echo '#!/bin/sh'; echo 'if [ -n "$WLAA_DIRECT_CHECK" ]; then n=2; [ -f /tmp/sim_one ] && n=1; i=0; while [ $i -lt $n ]; do echo "wlaa_direct loaded"; i=$((i+1)); done; fi'
      echo '[ -f /tmp/sim_badjson ] && case "$2" in *mib2h-new) exit 1 ;; esac'; echo '[ -s "$2" ] && [ `grep -o "{" "$2" | wc -l` = `grep -o "}" "$2" | wc -l` ]'; } > /mnt/app/eso/bin/jsonlint; chmod 755 /mnt/app/eso/bin/jsonlint
    echo "Current train = '${TRAIN_NOW:-MHI2_ER_VWG13_P4521_2}'" > /net/rcc/dev/shmem/version.txt
    cp $J /tmp/j0; snap > /tmp/s0
    cp $D/GEM/direct.esd /mnt/app/eso/hmi/engdefs/          # what the update itself copies
}
ready() { sh $D/final/menu_ready.sh $CARD HW medium; }
same() { snap > /tmp/now; $T/cmp -s /tmp/s0 /tmp/now; ok $? "$1"; }
for slot in /fs/sda0 /fs/sdb0; do
    unit $slot; ready; grep "^Installed" $D/update_result.txt > /dev/null; ok $? "$slot installs: `cat $D/update_result.txt`"
    [ -s $LIB ] && [ -f $P/on ]; ok $? "$slot library and switch"
    $T/cmp -s $A/devu-wlaa.so $D/devu-wlaa.so; ok $? "$slot new virtual phone"
    [ "`grep -c "\"LD_PRELOAD=/eso/lib/gal_dualscreen/libgal_hook.so:$LIB\"" $J`" = 1 ]; ok $? "$slot one entry with both"
    sed "s|:$LIB||" $J | $T/cmp -s - /tmp/j0; ok $? "$slot nothing else in the start-up file"
    $T/cmp -s $D/backup/smartphone_integrator.json /tmp/j0; ok $? "$slot backup"
    grep "\"$D/switch.sh\"" /mnt/app/eso/hmi/engdefs/direct.esd > /dev/null; ok $? "$slot menu points at this card"
    [ ! -f $CARD/Swdlautorun.txt ]; ok $? "$slot update does not start again"
    ls /tmp/wd_* > /dev/null 2>&1; no $? "$slot trial copies left"
    snap > /tmp/s1; sh $D/install.sh > /dev/null; ok $? "$slot again"; snap > /tmp/now; $T/cmp -s /tmp/s1 /tmp/now; ok $? "$slot again changes nothing"
    sh $D/switch.sh | grep "VIRTUAL USB" > /dev/null; ok $? "$slot switch to USB"; [ ! -f $P/on ]; ok $? "$slot off"
    sh $D/install.sh > /dev/null; [ ! -f $P/on ]; ok $? "$slot installing again keeps the choice"
    sh $D/switch.sh | grep DIRECT > /dev/null; ok $? "$slot switch to direct"
    echo "[1] DIRECT: unit 30.1% busy" > /tmp/wlaa.log; echo "12 DIRECT: x" > /tmp/wlaa_direct.log
    sh $D/log.sh > /tmp/out; grep "busy" /tmp/out > /dev/null && grep "Chosen: DIRECT" /tmp/out > /dev/null; ok $? "$slot status"
    grep "busy" $D/direct_log.txt > /dev/null; ok $? "$slot log on the card"
    cp $D/options*/UNINSTALL.txt $D/; ready; grep "^Removed" $D/update_result.txt > /dev/null; ok $? "$slot uninstalls"; same "$slot everything as before"
    [ ! -d $P ]; ok $? "$slot folder gone"
done
# refused, and nothing changed
try() { ready; grep "^NOT INSTALLED" $D/update_result.txt > /dev/null; ok $? "$1: refused"; [ ! -d $P ]; ok $? "$1: no files"; same "$1: nothing changed"; }
unit; rm $A/unit.conf; snap | grep -v direct.esd > /tmp/s0; try "a unit Wireless did not check"
unit; cp /json $J; snap | grep -v direct.esd > /tmp/s0; try "no cluster map"
unit; rm $A/devu-wlaa.so; snap | grep -v direct.esd > /tmp/s0; try "no Wireless"
unit; echo x > $D/libwlaa_direct.so; try "a cut library on the card"
unit; : > /tmp/sim_one; try "the unit loads only one library"
unit; echo 100 > /tmp/free_sys; try "no room for the start-up file"
unit; echo 100 > /tmp/free; try "no room"
unit; : > /tmp/ro_mnt_system; try "start-up file read-only"
unit; : > /tmp/ro_mnt_app; ready; grep "^NOT INSTALLED" $D/update_result.txt > /dev/null; ok $? "app read-only"; $T/cmp -s $J /tmp/j0; ok $? "app read-only: start-up file"
unit; : > /tmp/sim_badjson; try "the new start-up file fails its check"
unit; echo '{' >> $J; snap | grep -v direct.esd > /tmp/s0; try "a damaged start-up file"
# others on the same unit
unit; ready; rm -rf $A; sh $D/uninstall.sh > /dev/null; ok $? "after Wireless was removed"; $T/cmp -s $J /tmp/j0 && [ ! -d $P ]; ok $? "after Wireless was removed: clean"
unit; ready; cp /tmp/j0 $J; sh $D/log.sh | grep "NOT ACTIVE" > /dev/null; ok $? "says that the cluster map put the file back"; sh $D/install.sh > /dev/null; grep "$LIB" $J > /dev/null; ok $? "and installs again"
unit; ready; cp /json $J; sh $D/uninstall.sh > /dev/null; $T/cmp -s $J /json && [ ! -d $P ]; ok $? "cluster map removed first"
unit; ready; echo "a newer virtual phone, by Wireless" > $A/devu-wlaa.so; sh $D/uninstall.sh > /dev/null; grep newer $A/devu-wlaa.so > /dev/null; ok $? "a newer Wireless is left alone"
unit; ready; echo "a newer virtual phone, by Wireless" > $A/devu-wlaa.so; sh $D/install.sh > /dev/null; sh $D/uninstall.sh > /dev/null; grep newer $A/devu-wlaa.so > /dev/null; ok $? "and put back after installing again"
# the library stays as long as something may name it
unit; ready; : > /tmp/ro_mnt_system; sh $D/uninstall.sh > /tmp/out; no $? "uninstall, start-up file read-only"; [ -s $LIB ] && grep "$LIB" $J > /dev/null; ok $? "library kept"
rm /tmp/ro_mnt_system; sh $D/uninstall.sh > /dev/null; ok $? "then removed"; same "then as before"
unit; ready; : > $J; sh $D/uninstall.sh > /dev/null; no $? "uninstall, start-up file empty"; [ -s $LIB ]; ok $? "library kept with an empty start-up file"
unit; sh $D/uninstall.sh > /dev/null; ok $? "uninstall without an install"; $T/cmp -s $J /tmp/j0; ok $? "and nothing changed"
echo "direct card test: $PASS passed, $FAIL failed"; [ $FAIL = 0 ]
