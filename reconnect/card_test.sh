#!/bin/sh
# Card test in the unit simulator image: docker run ... -v <card>:/card:ro -v <lsd.sh>:/lsd.sh:ro -v .../reconnect:/r:ro mib-unit-sim:3 sh /r/card_test.sh
# It replaces system files: only ever inside the container.
if [ ! -f /.dockerenv ] || [ ! -d /simtools ] || [ ! -d /card/reconn ]; then echo "only in the simulator container"; exit 2; fi
T=/simtools; PASS=0; FAIL=0
ok() { if [ "$1" = 0 ]; then PASS=$((PASS+1)); else FAIL=$((FAIL+1)); echo "FAIL: $2"; fi; }
snap() { find /mnt/app /mnt/ota -type f | $T/sort | while read f; do $T/md5sum "$f"; done; }
L=/mnt/app/eso/hmi/lsd; E=/mnt/app/eso/hmi/engdefs; O=/mnt/ota/mib2h_reconnect
for p in mount sync; do rm -f /bin/$p; { echo '#!/bin/sh'; echo 'exit 0'; } > /bin/$p; chmod 755 /bin/$p; done
rm -f /bin/df; { echo '#!/bin/sh'; echo 'echo "/dev/mnand0t177 1404880 912191 `cat /tmp/free 2>/dev/null || echo 492689` 65% /mnt/app/"'; echo 'echo "/dev/mnand0t179 4730784 153056 `cat /tmp/free_ota 2>/dev/null || echo 4577728` 4% /mnt/ota/"'; } > /bin/df; chmod 755 /bin/df
size() { mkdir -p /ifs; rm -f /ifs/lsd.jxe; head -c 1 /dev/zero | dd of=/ifs/lsd.jxe bs=1 seek=$(($1 - 1)) 2>/dev/null; }
unit()
{
    rm -rf /mnt/app/eso /mnt/ota /fs /tmp/free /tmp/free_ota
    CARD=${1:-/fs/sda0}; D=$CARD/reconn; mkdir -p $L/jars $E /mnt/ota /net/rcc/dev/shmem $CARD
    cp -R /card/. $CARD/; cp /lsd.sh $L/lsd.sh; size 55840541
    echo "Current train = '${TRAIN_NOW:-MHI2_ER_VWG13_P4521_2}'" > /net/rcc/dev/shmem/version.txt
    snap > /tmp/s0
    cp $D/GEM/reconn.esd $E/         # what the update itself copies
}
ready() { sh $D/final/menu_ready.sh $CARD HW medium; }
same() { snap > /tmp/now; $T/cmp -s /tmp/s0 /tmp/now; ok $? "$1"; }
loaded() { sh $D/lsd_jar.sh loaded Reconnect.jar > /dev/null 2>&1; }

# would the patch change anything after a restart? (only with PATCH_ON; the first card did it without LOG_ONLY)
active() { if [ -n "$FIRST_CARD" ]; then [ ! -f $O/LOG_ONLY ]; else [ -f $O/PATCH_ON ]; fi; }
# parts, each in a container of its own: a card slot, "refuse", or "faults"
if [ "$1" = faults ]; then
# R2: the unit goes off right after the start line is written, with the log only asked for
unit; cp $D/options*/LOG_ONLY.txt $D/; mv $D/lsd_jar.sh $D/lsd_jar.real
{ echo 'sh `dirname $0`/lsd_jar.real "$@"; r=$?'; echo 'if [ "$1" = add ]; then kill -9 $PPID; fi'; echo 'exit $r'; } > $D/lsd_jar.sh
sh $D/install.sh > /dev/null 2>&1; mv $D/lsd_jar.real $D/lsd_jar.sh; loaded; ok $? "R2 cut off: loaded"
if active; then ok 1 "R2 cut off during a log only install: the patch is on"; else ok 0; fi
# R2: the menu still runs the patch until the restart after an uninstall
unit; sh $D/install.sh > /dev/null; active; ok $? "R2 patch on"; sh $D/uninstall.sh > /dev/null
if active; then ok 1 "R2 uninstalled: still changes things until the restart"; else ok 0; fi
unit; cp $D/options*/LOG_ONLY.txt $D/; sh $D/install.sh > /dev/null; sh $D/uninstall.sh > /dev/null
if active; then ok 1 "R2 log only, uninstalled: the patch goes on until the restart"; else ok 0; fi
# R3: lsd.sh gone or damaged: the copy from before stays
for how in gone empty cut; do
    unit; sh $D/install.sh > /dev/null
    case $how in gone) rm $L/lsd.sh ;; empty) : > $L/lsd.sh ;; cut) sed '/^\$J9 /,$d' /lsd.sh > $L/lsd.sh ;; esac
    sh $D/uninstall.sh > /tmp/out 2>&1; r=$?
    [ -s $L/lsd.sh.before_Reconnect ]; ok $? "R3 lsd.sh $how: the copy is gone"
    if [ $r = 0 ] || grep "^Removed" /tmp/out > /dev/null; then ok 1 "R3 lsd.sh $how: says it is removed"; else ok 0; fi
    # Retrying the install must not discard the backup that uninstall just kept.
    sh $D/install.sh > /tmp/out 2>&1; r=$?
    [ $r != 0 ]; ok $? "R3 lsd.sh $how: reinstall accepted"
    $T/cmp -s /lsd.sh $L/lsd.sh.before_Reconnect; ok $? "R3 lsd.sh $how: reinstall lost the original"
    $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 lsd.sh $how: reinstall lost the jar"
done
# R3: the launch line is still there but the helper refuses the file, or the helper itself fails: an earlier install keeps its files
for how in head path helper; do
    unit; sh $D/install.sh > /dev/null; echo "1 +0s MENU STARTED" > $O/log.txt
    case $how in
        head) sed -n '/^\$J9 /,$p' /lsd.sh > $L/lsd.sh ;;
        path) grep -v 'Xbootclasspath/a:' /lsd.sh > $L/lsd.sh ;;
        helper) { echo '#!/bin/sh'; echo 'echo "cannot run" >&2; exit 1'; } > $D/lsd_jar.sh ;;
    esac
    sh $D/install.sh > /tmp/out 2>&1; r=$?
    [ $r != 0 ]; ok $? "R3 $how: reinstall accepted"
    case $how in head) w="looks truncated" ;; path) w="class path line missing" ;; helper) w="cannot run" ;; esac
    grep "$w" /tmp/out > /dev/null; ok $? "R3 $how: stopped somewhere else: `sed -n '$p' /tmp/out`"
    $T/cmp -s /lsd.sh $L/lsd.sh.before_Reconnect; ok $? "R3 $how: reinstall lost the original"
    $T/cmp -s /card/reconn/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 $how: reinstall lost the jar"
    [ -f $O/log.txt ]; ok $? "R3 $how: reinstall lost the log"
done
# R3: the installed lsd.sh cut just before the launch line still names Reconnect: that is no install
unit; sh $D/install.sh > /dev/null; sed '/^\$J9 /,$d' $L/lsd.sh > /tmp/cut; cp /tmp/cut $L/lsd.sh; sh $D/install.sh > /tmp/out 2>&1; r=$?
if [ $r = 0 ] || grep RECONNECT_OK /tmp/out > /dev/null; then ok 1 "R3 no launch line, but says all is well"; else ok 0; fi
# R3: a first install that fails after the helper has copied the jar still leaves nothing
unit; sed -n '/^\$J9 /,$p' /lsd.sh > $L/lsd.sh; rm $E/reconn.esd; snap > /tmp/s0; sh $D/install.sh > /dev/null 2>&1; same "R3 a failed first install leaves something: `ls $L/jars`"
grep "^Copied" $D/lsd_jar.log > /dev/null 2>&1; ok $? "R3 failed first install: the helper never copied the jar"
# R3: only the copy is left of an earlier install: the jar of a failed try goes again, and the next card is the one installed
unit; sh $D/install.sh > /dev/null; rm $L/jars/Reconnect.jar; sed -n '/^\$J9 /,$p' /lsd.sh > $L/lsd.sh; sh $D/install.sh > /tmp/out 2>&1; r=$?
[ $r != 0 ] && grep "looks truncated" /tmp/out > /dev/null; ok $? "R3 copy only: stopped somewhere else: `sed -n '$p' /tmp/out`"
$T/cmp -s /lsd.sh $L/lsd.sh.before_Reconnect; ok $? "R3 copy only: the failed try lost the original"
[ ! -f $L/jars/Reconnect.jar ]; ok $? "R3 copy only: the jar of the failed try stays"
cp /lsd.sh $L/lsd.sh; cp $D/Reconnect.jar /tmp/j; echo X | dd of=/tmp/j bs=1 seek=100 count=1 conv=notrunc 2>/dev/null; mv /tmp/j $D/Reconnect.jar
sh $D/install.sh > /dev/null 2>&1; $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 copy only: the next card of the same size is not the one installed"
# R3: only the log is left of an earlier install: a failed try keeps it
unit; mkdir -p $O; echo "1 +0s MENU STARTED" > $O/log.txt; { echo '#!/bin/sh'; echo 'echo "cannot run" >&2; exit 1'; } > $D/lsd_jar.sh; sh $D/install.sh > /tmp/out 2>&1; r=$?
[ $r != 0 ] && grep "cannot run" /tmp/out > /dev/null; ok $? "R3 log only: stopped somewhere else: `sed -n '$p' /tmp/out`"
[ -f $O/log.txt ]; ok $? "R3 log only: the failed try lost the log"
# R3: the helper adds the line and then fails: lsd.sh names the jar, so the jar and the copy stay
unit; mv $D/lsd_jar.sh $D/lsd_jar.real
{ echo 'if [ -f `dirname $0`/added ]; then echo "cannot run" >&2; exit 1; fi'; echo 'sh `dirname $0`/lsd_jar.real "$@"; r=$?'; echo 'if [ "$1" = add ]; then : > `dirname $0`/added; fi'; echo 'exit $r'; } > $D/lsd_jar.sh
sh $D/install.sh > /tmp/out 2>&1; r=$?; mv $D/lsd_jar.real $D/lsd_jar.sh
[ $r != 0 ]; ok $? "R3 helper fails after the line is in: says installed"
loaded; ok $? "R3 helper fails after the line is in: the test did not get that far"
$T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 helper fails after the line is in: lsd.sh names a jar that was taken away"
$T/cmp -s /lsd.sh $L/lsd.sh.before_Reconnect; ok $? "R3 helper fails after the line is in: the copy was taken away"
# R3: a build of the same size is refused on a damaged lsd.sh, lsd.sh is put back from the copy, the same card again: the card's build is in
for how in empty head; do
    unit; sh $D/install.sh > /dev/null; cp $D/Reconnect.jar /tmp/j; echo X | dd of=/tmp/j bs=1 seek=100 count=1 conv=notrunc 2>/dev/null; mv /tmp/j $D/Reconnect.jar
    case $how in empty) : > $L/lsd.sh ;; head) sed -n '/^\$J9 /,$p' /lsd.sh > $L/lsd.sh ;; esac
    sh $D/install.sh > /tmp/out 2>&1; r=$?; [ $r != 0 ]; ok $? "R3 put back, $how: the damaged lsd.sh was accepted"
    $T/cmp -s /card/reconn/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 put back, $how: the refused run changed the jar"
    cp $L/lsd.sh.before_Reconnect $L/lsd.sh
    { echo 'mv() { if [ "$1" = "$L/jars/$N.new" ]; then return 1; fi; command mv "$@"; }'; sed 1d $D/install.sh; } > $D/install_fail.sh; cp $L/lsd.sh /tmp/l
    sh $D/install_fail.sh > /tmp/out 2>&1; r=$?; [ $r != 0 ] && grep "could not replace" /tmp/out > /dev/null; ok $? "R3 put back, $how: a failed copy is not reported: `sed -n '$p' /tmp/out`"
    [ ! -f $L/jars/Reconnect.jar.new ]; ok $? "R3 put back, $how: a failed copy left the staged jar"
    cp /tmp/l $L/lsd.sh; sh $D/install.sh > /tmp/out 2>&1; grep RECONNECT_OK /tmp/out > /dev/null; ok $? "R3 put back, $how: not installed: `sed -n '$p' /tmp/out`"
    $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 put back, $how: says installed, but the earlier build of the same size stays"
    sh $D/uninstall.sh > /dev/null; same "R3 put back, $how: uninstall leaves something: `ls $L/jars`"
done
# R3: lsd.sh without Reconnect's line, its jar still there, a card with a build of another size: lsd_jar.sh copies it, install.sh must not copy again
unit; sh $D/install.sh > /dev/null; cp $L/lsd.sh.before_Reconnect $L/lsd.sh; echo x >> $D/Reconnect.jar; wc -c < $D/Reconnect.jar | awk '{ print $1 }' > $D/JAR_SIZE
{ echo 'mv() { if [ "$1" = "$L/jars/$N.new" ]; then return 1; fi; command mv "$@"; }'; sed 1d $D/install.sh; } > $D/install_fail.sh
sh $D/install_fail.sh > /tmp/out 2>&1; r=$?; [ $r = 0 ] && grep RECONNECT_OK /tmp/out > /dev/null; ok $? "R3 another size: copied twice, and the second copy failed: `sed -n '$p' /tmp/out`"
$T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 another size: the card's build is not the one installed"
# R3: the same size, and /mnt/app cannot be made writable for the copy after lsd.sh is accepted: said so, nothing copied, and the next run does it
unit; sh $D/install.sh > /dev/null; cp $L/lsd.sh.before_Reconnect $L/lsd.sh; cp $D/Reconnect.jar /tmp/j; echo X | dd of=/tmp/j bs=1 seek=100 count=1 conv=notrunc 2>/dev/null; mv /tmp/j $D/Reconnect.jar
{ echo 'mount() { if [ "$1 $2" = "-uw /mnt/app" ] && [ -z "$ONCE" ]; then ONCE=1; return 1; fi; command mount "$@"; }'; sed 1d $D/install.sh; } > $D/install_fail.sh
sh $D/install_fail.sh > /tmp/out 2>&1; r=$?; [ $r != 0 ] && grep "read-only" /tmp/out > /dev/null; ok $? "R3 same size, read-only: went on: `sed -n '$p' /tmp/out`"
$T/cmp -s /card/reconn/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 same size, read-only: the jar was changed"
[ ! -f $L/jars/Reconnect.jar.new ]; ok $? "R3 same size, read-only: a staged jar was written"
sh $D/install.sh > /tmp/out 2>&1; grep RECONNECT_OK /tmp/out > /dev/null && $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 same size, read-only: the next run did not install the card's build: `sed -n '$p' /tmp/out`"
# R3: the same, with the copy itself failing, and the next run without lsd.sh put back
unit; sh $D/install.sh > /dev/null; cp $L/lsd.sh.before_Reconnect $L/lsd.sh; cp $D/Reconnect.jar /tmp/j; echo X | dd of=/tmp/j bs=1 seek=100 count=1 conv=notrunc 2>/dev/null; mv /tmp/j $D/Reconnect.jar
{ echo 'cp() { if [ "$2" = "$L/jars/$N.new" ]; then return 1; fi; command cp "$@"; }'; sed 1d $D/install.sh; } > $D/install_fail.sh
sh $D/install_fail.sh > /tmp/out 2>&1; r=$?; [ $r != 0 ] && grep "could not replace" /tmp/out > /dev/null; ok $? "R3 same size, copy fails: not reported: `sed -n '$p' /tmp/out`"
$T/cmp -s /card/reconn/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 same size, copy fails: the earlier build does not stay"
sh $D/install.sh > /tmp/out 2>&1; grep RECONNECT_OK /tmp/out > /dev/null && $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 same size, copy fails: the next run did not install the card's build: `sed -n '$p' /tmp/out`"
# R3: the size of the jar on the unit cannot be read: no guess whether lsd_jar.sh will copy
unit; sh $D/install.sh > /dev/null; cp $D/Reconnect.jar /tmp/j; echo X | dd of=/tmp/j bs=1 seek=100 count=1 conv=notrunc 2>/dev/null; mv /tmp/j $D/Reconnect.jar
{ echo 'ls() { case "$*" in *lsd/jars/Reconnect.jar) return 1 ;; esac; command ls "$@"; }'; sed 1d $D/install.sh; } > $D/install_fail.sh
sh $D/install_fail.sh > /tmp/out 2>&1; r=$?; [ $r != 0 ] && grep "cannot be read" /tmp/out > /dev/null; ok $? "R3 size not readable: went on: `sed -n '$p' /tmp/out`"
$T/cmp -s /card/reconn/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R3 size not readable: the jar was changed"
# R3: another jar's line that differs from ours in one character is not ours: a failed first install still leaves nothing
unit; { echo 'BOOTCLASSPATH="$BOOTCLASSPATH -Xbootclasspath/p:$BASE_DIR/lsd/jars/ReconnectXjar"'; sed -n '/^\$J9 /,$p' /lsd.sh; } > $L/lsd.sh; rm $E/reconn.esd; snap > /tmp/s0
sh $D/install.sh > /tmp/out 2>&1; grep "looks truncated" /tmp/out > /dev/null; ok $? "R3 near name: stopped somewhere else: `sed -n '$p' /tmp/out`"
same "R3 near name: a failed first install leaves something: `ls $L/jars`"
# R4: another build of the same size, an empty jar, a cut jar
unit; sh $D/install.sh > /dev/null; cp $D/Reconnect.jar /tmp/j; echo X | dd of=/tmp/j bs=1 seek=100 count=1 conv=notrunc 2>/dev/null; mv /tmp/j $D/Reconnect.jar
[ "`wc -c < $D/Reconnect.jar`" = "`wc -c < $L/jars/Reconnect.jar`" ]; ok $? "R4 same size"
# Fail only the final rename. Keep the original jar and allow the next install to retry.
{ echo 'mv() { if [ "$1" = "$L/jars/$N.new" ]; then return 1; fi; command mv "$@"; }'; sed 1d $D/install.sh; } > $D/install_fail.sh
sh $D/install_fail.sh > /tmp/out 2>&1; r=$?
if [ $r = 0 ] || grep RECONNECT_OK /tmp/out > /dev/null; then ok 1 "R4 failed rename reported success"; else ok 0; fi
$T/cmp -s /card/reconn/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R4 failed rename changed the installed jar"
[ ! -f $L/jars/Reconnect.jar.new ]; ok $? "R4 failed rename left the staged jar"
grep "could not replace" /tmp/out > /dev/null; ok $? "R4 failed rename: stopped somewhere else: `sed -n '$p' /tmp/out`"
active; ok $? "R4 failed rename switched the patch off"
sh $D/install.sh > /dev/null; $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "R4 another build of the same size is not copied"
sh $D/uninstall.sh > /dev/null; same "R4 uninstall after an update leaves something: `ls $L/jars`"
unit; : > $D/Reconnect.jar; ready; same "R4 an empty jar is installed"
unit; dd if=/card/reconn/Reconnect.jar of=$D/Reconnect.jar bs=1000 count=3 2>/dev/null; ready; same "R4 a cut jar is installed"
unit; sh $D/install.sh > /dev/null; echo x >> $L/jars/Reconnect.jar; sh $D/install.sh > /dev/null; sh $D/uninstall.sh > /dev/null; same "R4 uninstall after a build of another size leaves something: `ls $L/jars`"
# R5: an update that is refused, with an earlier install
unit /fs/sdb0; ready; cp $D/GEM/reconn.esd $E/; rm $D/Reconnect.jar; ready
loaded; ok $? "R5 the earlier install stays"
grep "\"$D/log.sh\"" $E/reconn.esd > /dev/null 2>&1; ok $? "R5 refused update: no green menu screen for this card"
unit; mkdir $E/reconn.esd.new; sh $D/install.sh > /tmp/out 2>&1; if grep RECONNECT_OK /tmp/out > /dev/null; then ok 1 "R5 no menu screen, but says all is well"; else ok 0; fi; rm -rf $E/reconn.esd.new $E/reconn.esd/
# R9: the card is full while the log is saved
unit; sh $D/install.sh > /dev/null; echo old > $O/log_old.txt; echo "1 +0s MENU STARTED" > $O/log.txt
{ echo 'cat() { echo part; return 1; }'; sed 1d $D/log.sh; } > $D/log_full.sh; sh $D/log_full.sh > /tmp/out 2>&1
if grep "^Saved" /tmp/out > /dev/null; then ok 1 "R9 a cut log is called saved"; else ok 0; fi
elif [ "$1" != refuse ]; then
    C=$1
    unit $C; ready
    grep RECONNECT_OK $D/update_result.txt > /dev/null; ok $? "$C: installed: `cat $D/update_result.txt`"
    loaded; ok $? "$C: loaded"
    $T/cmp -s $D/Reconnect.jar $L/jars/Reconnect.jar; ok $? "$C: the jar is complete"
    [ "`grep -c Reconnect.jar $L/lsd.sh`" = 1 ]; ok $? "$C: one line"
    [ "`grep -v Reconnect.jar $L/lsd.sh | $T/md5sum`" = "`$T/md5sum < /lsd.sh`" ]; ok $? "$C: the rest of lsd.sh is unchanged"
    grep "\"$D/log.sh\"" $E/reconn.esd > /dev/null; ok $? "$C: the menu names this card"
    active; ok $? "$C: patch on"
    [ ! -f $CARD/Swdlautorun.txt ]; ok $? "$C: no update loop"
    sh $D/install.sh > /dev/null; [ "`grep -c Reconnect.jar $L/lsd.sh`" = 1 ]; ok $? "$C: installed twice, still one line"
    sh $D/log.sh | grep "No log yet" > /dev/null; ok $? "$C: no log yet"
    echo "1 +0s MENU STARTED, patch on" > $O/log.txt; sh $D/log.sh > /tmp/out; grep "MENU STARTED" $D/reconnect_log.txt > /dev/null; ok $? "$C: log saved"
    echo "old" > $O/log_old.txt; sh $D/log.sh > /dev/null; [ "`$T/head -1 $D/reconnect_log.txt 2>/dev/null || sed -n 1p $D/reconnect_log.txt`" = old ]; ok $? "$C: old log first"
    sh $D/uninstall.sh > /tmp/out; same "$C: uninstall leaves nothing: `cat /tmp/out`"
else
unit; cp $D/options*/LOG_ONLY.txt $D/; ready; if active; then ok 1 "log only"; else loaded; ok $? "log only"; fi
rm $D/LOG_ONLY.txt; sh $D/install.sh > /dev/null; active; ok $? "log only taken off again"
cp $D/options*/UNINSTALL.txt $D/; ready; same "uninstall by the update"
# refused: nothing may change
TRAIN_NOW=MHI2_ER_VWG13_K4525_1; unit; ready; same "another train"; TRAIN_NOW=MHI2_ER_VWG13_P45210; unit; ready; same "a longer train name"; TRAIN_NOW=
unit; size 55840540; ready; same "another menu software"
unit; echo 900 > /tmp/free; ready; same "no space on /mnt/app"
unit; echo 900 > /tmp/free_ota; ready; same "no space on /mnt/ota"
unit; rm $D/Reconnect.jar; ready; same "jar missing"
unit; sed 's/^\$J9 /#J9 /' /lsd.sh > $L/lsd.sh; rm $E/reconn.esd; snap > /tmp/s0; cp $D/GEM/reconn.esd $E/; ready; same "an unknown lsd.sh is left alone: `$T/diff /tmp/s0 /tmp/now 2>/dev/null`"
fi
echo "$PASS passed, $FAIL failed"; [ $FAIL = 0 ]
