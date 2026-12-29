#!/usr/bin/env python3
"""Host test of wlaa_hotspot.c with a stand-in for the unit's settings tool."""
import hashlib, os, pathlib, subprocess, sys, tempfile, time
here = pathlib.Path(__file__).resolve().parent
t = pathlib.Path(tempfile.mkdtemp(prefix="wlaa_hs_"))
n = 0
def ok(c, what):
    global n
    if not c: sys.exit("wlaa_hotspot test: FAIL " + what)
    n += 1
(t / "pc").write_text(f"""#!/bin/sh
echo "$*" >> {t}/calls
[ -f {t}/hang ] && exec sleep 30
case "$1" in
i:28836065:41) if [ -n "$2" ]; then [ -f {t}/stuck ] || echo "$2" > {t}/sw; else cat {t}/sw 2>/dev/null; fi ;;
i:1062713629:3) if [ -n "$2" ]; then [ -f {t}/chstuck ] || {{ echo "$2" > {t}/ch; [ -f {t}/newcfg ] && {{ sed "s/Channel=.*/Channel=$2,4/" {t}/cfg > {t}/cfg.n; mv {t}/cfg.n {t}/cfg; }}; }}; else cat {t}/ch 2>/dev/null; fi ;;
s:28836065:39) cat {t}/pw 2>/dev/null ;;
s:1062713629:2) if [ -n "$2" ]; then echo w >> {t}/writes; if [ -f {t}/garble ]; then rm {t}/garble; echo A > {t}/blob; else printf '%s\\n' "$2" > {t}/blob; fi; else cat {t}/blob 2>/dev/null; fi ;;
esac
exit 0
"""); (t / "pc").chmod(0o755)
# the unit's Wi-Fi tool: remembers channel, mode and whether the hotspot runs
(t / "uap").write_text(f"""#!/bin/sh
echo "$*" >> {t}/uaps
case "$1" in
sys_cfg_bss_status) echo "BSS status = `cat {t}/bss`" ;;
bss_stop) echo stopped > {t}/bss; echo "BSS stopped!" ;;
bss_start) if [ -f {t}/lazy ]; then rm {t}/lazy; else echo started > {t}/bss; echo "BSS started!"; fi ;;
sys_cfg_channel)
    if [ -n "$2" ]; then
        if [ -f {t}/refuse ]; then rm {t}/refuse; echo "ERR:Could not set channel!"; exit 1; fi
        [ -f {t}/deaf ] || echo "$2 $3" > {t}/radio; echo "Channel setting successful"; exit 0
    fi
    [ -f {t}/odd ] && {{ echo "what?"; exit 0; }}
    read c m < {t}/radio
    case $m in
    1|3|5)  # automatic: the unit picks a channel; "pick": 11, where the second half can only lie below
        if [ -f {t}/forgets ]; then echo "Mode    = Manual"; else echo "Mode    = ACS"; fi
        if [ $c = 0 ]; then c=6; if [ -f {t}/pick ]; then c=11; if [ $m = 3 ]; then m=5; fi; fi; fi ;;
    *) echo "Mode    = Manual" ;;
    esac
    echo "Channel = $c"
    case $m in 0|1) echo "no secondary channel" ;; 2|3) echo "secondary channel is above primary channel" ;; *) echo "secondary channel is below primary channel" ;; esac ;;
esac
exit 0
"""); (t / "uap").chmod(0o755)
exe = t / "hs"
subprocess.run(["cc", "-Wall", "-Wextra", "-Werror", "-o", exe, here / "wlaa_hotspot.c", f'-DWLAA_DIR="{t}"', f'-DPC="{t}/pc"',
                f'-DAP_CFG="{t}/cfg"', f'-DAP_KEY="{t}/key"', f'-DHAND_PASSWORD="{t}/hand"', f'-DPAGE="{t}/page.sh"', "-DPC_WAIT=3", f'-DUAPUTL="{t}/uap"', f'-DCHOICE="{t}/c_"', "-DSETTLE=1", "-DSETTLE_MAX=4"], check=True)
run = lambda m: subprocess.run([exe, m], capture_output=True, text=True)
key, SSID = t / "key", "My Golf_4711"
def cfg(pw, ssid=SSID, upper=False):
    k = hashlib.pbkdf2_hmac("sha1", pw.encode(), ssid.encode(), 4096, 32).hex()
    (t / "cfg.new").write_text(f'ap_config={{\n Channel=11,4\n SSID="{ssid}"\n AP_MAC=02:00:00:00:00:01\n PSK={k.upper() if upper else k}\n}}\n')
    os.replace(t / "cfg.new", t / "cfg")
# the switch
r = run("on"); ok(r.returncode == 1 and "does not say" in r.stdout and " 1\n" not in (t / "calls").read_text(), "no answer: nothing written")
(t / "sw").write_text("1\n"); (t / "calls").unlink(); r = run("on")
ok(r.returncode == 0 and "Hotspot: on." in r.stdout and " 1\n" not in (t / "calls").read_text(), "already on: nothing written")
(t / "sw").write_text("0\n"); r = run("on"); ok(r.returncode == 0 and "now on" in r.stdout and (t / "sw").read_text() == "1\n", "off: switched on")
(t / "sw").write_text("7\n"); r = run("on"); ok(r.returncode == 1 and (t / "sw").read_text() == "7\n", "odd value left alone")
# the password
ok(run("find").returncode == 1 and not key.exists(), "no hotspot file")
for pw in ("abcdefgh", "s3cret pass", "x" * 63):
    cfg(pw, upper=pw[0] == "s"); (t / "pw").write_text(pw + "\n")
    ok(run("find").returncode == 0 and key.read_text() == pw and key.stat().st_mode & 0o777 == 0o600, "current password")
cfg("the new one"); ok(run("find").returncode == 1 and not key.exists(), "old password refused and removed")
(t / "pw").unlink()
(t / "blob").write_text('{"SSID":"' + SSID + '","Key0":"the new one","x":"another string"}\n')
ok(run("find").returncode == 0 and key.read_text() == "the new one", "stored hotspot block")
(t / "blob").unlink(); cfg("typed in it"); (t / "hand").write_text("typed in it\n")
ok(run("find").returncode == 0 and key.read_text() == "typed in it", "typed-in password")
(t / "cfg").write_text(' SSID="a"\n AP_MAC=02:00:00:00:00:01\n PSK=plain words\n'); ok(run("find").returncode == 0, "plain password in the unit's file")
cfg("typed in it"); (t / "hand").unlink(); key.unlink(); (t / "hang").touch(); s = time.time()
ok(run("find").returncode == 1 and time.time() - s < 10, "a silent settings tool does not hold us"); (t / "hang").unlink()
# a new name and password in the stored hotspot
import json
A, B2 = "Golf \\ of \"C\"", 'old "pass" 1\\'
def blob(d, end="\n"):
    r = d if isinstance(d, bytes) else json.dumps(d).encode()
    (t / "blob").write_bytes(r + end.encode())
def stored(): return json.loads((t / "blob").read_text())
def do(m, f="before"): return subprocess.run([exe, m, t / f], capture_output=True, text=True)
def doc(ssid=A, pw=B2, num=1): return {"WLANActive": True, "WLANAP": {"Identifier": 1, "Name": "x", "Key0": "other key", f"Key{num}": pw, "KeyNumber": num,
    "SSIDBroadcast": True, "SSID": ssid, "CryptoModel": 7, "Channel": 11, "Active": True}, "WLANClient": [{"SSID": "home } net", "Key0": "their \\\" key"}], "n": -1.5e3, "z": None}
def cfg2(pw, ssid):       # as the unit writes it: no escapes
    cfg(pw, ssid=ssid)
writes = lambda: (t / "writes").read_text().count("w") if (t / "writes").exists() else 0
for lines in (False, True):          # written in one line, or spread over many
    for f in ("before",): (t / f).unlink(missing_ok=True)
    cfg2(B2, A); blob(json.dumps(doc(), indent=2 if lines else None).encode()); r = do("new"); d = stored(); w = doc()
    nn, np = d["WLANAP"]["SSID"], d["WLANAP"]["Key1"]
    ok(r.returncode == 0 and nn != A and len(nn) == 8 and nn.startswith("MIB-") and len(np) == 12, "new hotspot")
    w["WLANAP"]["SSID"], w["WLANAP"]["Key1"] = nn, np; ok(d == w, "everything else is as it was")
    ok(nn not in r.stdout and np not in r.stdout, "the new ones are not printed")
    ok((t / "before").read_text() == A + "\n" + B2 + "\n" and (t / "before").stat().st_mode & 0o777 == 0o600, "old ones kept")
    k = writes(); r = do("new"); ok(r.returncode == 1 and writes() == k and stored() == d, "not twice before a restart")
    cfg2(np, nn); r = do("new"); ok(r.returncode == 0 and (t / "before").read_text().startswith(A), "the first old ones stay")
    d = stored(); cfg2(d["WLANAP"]["Key1"], d["WLANAP"]["SSID"]); r = do("old"); ok(r.returncode == 0 and stored() == doc(), "old ones back")
k = writes()
ok(do("old", "none").returncode == 1, "nothing to put back")
for what, b in (("none stored", {"WLANActive": True}), ("another name", doc(ssid="x")), ("another password", doc(pw="not this one")), ("two names", json.dumps(doc()).replace('"Channel"', '"SSID"').encode()),
                ("cut off", json.dumps(doc()).encode()[:-9]), ("not JSON", b"\x01\x02\x03\x04\x05"), ("a special letter", doc() | {"more": "caf?"}), ("another", json.dumps(doc() | {"more": "caf\u00e9"}, ensure_ascii=False).encode()), ("odd key number", doc() | {"WLANAP": doc()["WLANAP"] | {"KeyNumber": 12}})):
    cfg2(B2, A); blob(b); was = (t / "blob").read_bytes(); ok(do("new").returncode == 1 and (t / "blob").read_bytes() == was and writes() == k, "refused: " + what)
(t / "blob").unlink(); ok(do("new").returncode == 1 and writes() == k, "no answer")
blob(doc()); (t / "cfg").unlink(); ok(do("new").returncode == 1 and writes() == k, "hotspot not running")
cfg2(B2, A); (t / "before").unlink(); ok(do("new", "no/such/folder").returncode == 1 and writes() == k and stored() == doc(), "no backup, no change")
(t / "garble").touch(); r = do("new"); ok(r.returncode == 1 and "did not take" in r.stdout and stored() == doc(), "a bad write is put back")
# off and state
(t / "sw").write_text("1\n"); ok(run("state").stdout == "on\n" and run("off").returncode == 0 and (t / "sw").read_text() == "0\n" and run("state").stdout == "off\n", "off")
(t / "blob").unlink()
(t / "page.sh").write_text(f"echo x >> {t}/paged\n")
# the stored channel
hs = lambda *a: subprocess.run([exe, *a], capture_output=True, text=True)
def pcs(): return [l for l in (t / "calls").read_text().splitlines() if l.startswith("i:1062713629:3 ")]
ok(hs("channel").returncode == 1 and hs("channel", "6").returncode == 1 and not pcs(), "channel: no answer, nothing written")
(t / "ch").write_text("11\n"); (t / "sw").write_text("0\n"); ok(hs("channel").stdout == "11\n", "channel read")
for bad in ("14", "x", "-1", "1x", "", "011"): ok(hs("channel", bad).returncode == 2 and not pcs(), "channel refused: " + bad)
ok(hs("channel", "11").returncode == 0 and not pcs(), "the same channel is not written")
for c in ("0", "1", "13", "6"): ok(hs("channel", c).returncode == 0 and hs("channel").stdout == c + "\n", "channel " + c)
(t / "chstuck").touch(); ok(hs("channel", "3").returncode == 1 and hs("channel").stdout == "6\n", "channel not taken"); (t / "chstuck").unlink()
# channel and width of the running hotspot
def state(ch, mode, bss="started", sw="1"):
    cfg("first pass"); (t / "radio").write_text(f"{ch} {mode}\n"); (t / "bss").write_text(bss + "\n"); (t / "sw").write_text(sw + "\n"); (t / "uaps").write_text("")
def choose(ch=None, w=None):
    for k, v in (("channel", ch), ("width", w)):
        (t / ("c_" + k)).unlink(missing_ok=True)
        if v is not None: (t / ("c_" + k)).write_text(f"{v}\n")
sets = lambda: [l for l in (t / "uaps").read_text().splitlines() if not l.startswith("sys_cfg_bss") and l != "sys_cfg_channel"]
is_ = lambda: (t / "radio").read_text().strip()
state(11, 4); choose(); ok(hs("radio").returncode == 0 and (t / "uaps").read_text() == "", "nothing chosen: the tool isn't even called")
ok(hs("running").stdout == "11 40\n", "running")
want = [(None, 20, "11 0"), (0, 20, "0 1"), (0, None, "0 3"), (6, None, "6 2"), (7, None, "7 4")] + [(c, 20, f"{c} 0") for c in (1, 6)]
for c, w, r in want:
    state(11, 4); choose(c, w); ok(hs("radio").returncode == 0 and is_() == r and sets() == ["bss_stop", "sys_cfg_channel " + r, "bss_start"] and (t / "bss").read_text() == "started\n", f"channel {c} width {w}")
    (t / "uaps").write_text(""); ok(hs("radio").returncode == 0 and sets() == [], "right already: left alone")
# automatic and the unit picks 11: only the width can be compared, not the side of the second half (issue 13)
(t / "pick").touch()
for w, r in ((None, "0 3"), (20, "0 1")):
    state(11, 4); choose(0, w); ok(hs("radio").returncode == 0 and is_() == r and sets().count("bss_stop") == 1, f"automatic picks 11, width {w}: taken")
    (t / "uaps").write_text(""); ok(hs("radio").returncode == 0 and sets() == [], f"automatic picks 11, width {w}: left alone")
state(0, 3); choose(0, 20); ok(hs("radio").returncode == 0 and is_() == "0 1", "automatic, another width: set")
state(11, 5); choose(11); ok(hs("radio").returncode == 0 and is_() == "11 4", "11 chosen, 11 picked by the unit: set")
# a tool that says "Manual" once the channel is picked: our own setting and the unit's file count
(t / "forgets").touch()
state(11, 4); choose(0); ok(hs("radio").returncode == 0 and is_() == "0 3" and sets().count("bss_stop") == 1, "no word of automatic: taken")
state(0, 3); (t / "cfg").write_text((t / "cfg").read_text().replace("Channel=11,4", "Channel=0,3")); ok(hs("radio").returncode == 0 and sets() == [], "no word of automatic, the unit's file has it: left alone")
(t / "forgets").unlink(); (t / "pick").unlink()
state(6, 0); choose(6); ok(hs("radio", "40").returncode == 0 and is_() == "6 2", "back to 40")
state(11, 0); choose(); ok(hs("radio", "40").returncode == 0 and is_() == "11 4", "back to 40, the unit's channel")
choose(1, 20)
state(11, 4, sw="0"); ok(hs("radio").returncode == 0 and sets() == [], "hotspot switched off: left alone")
state(11, 4, bss="stopped"); ok(hs("radio").returncode == 0 and sets() == [], "hotspot not up: left alone")
state(11, 4); (t / "odd").touch(); ok(hs("radio").returncode == 0 and sets() == [], "answer not known: left alone"); (t / "odd").unlink()
state(11, 4); (t / "refuse").touch(); ok(hs("radio").returncode == 1 and is_() == "11 4" and (t / "bss").read_text() == "started\n", "refused: old one, and up again")
state(11, 4); (t / "lazy").touch(); ok(hs("radio").returncode == 0 and sets().count("bss_start") == 2 and is_() == "1 0", "slow start: tried again")
state(11, 4); (t / "deaf").touch(); ok(hs("radio").returncode == 1 and sets().count("bss_stop") == 1, "not taken: said so, once"); (t / "deaf").unlink()
state(11, 4); (t / "wlaa.radio_lock").write_text("999999\n"); ok(hs("radio").returncode == 0 and is_() == "1 0" and not (t / "wlaa.radio_lock").exists(), "a dead one's lock")
state(11, 4); a, b = (subprocess.Popen([exe, "radio"]) for _ in "ab"); ok(a.wait() == b.wait() == 0 and sets().count("bss_stop") == 1, "two at once: one change")
for junk in ("99", "x", "", "6 2"): state(11, 4); choose(junk, "21"); ok(hs("radio").returncode == 0 and sets() == [], "junk choice " + junk)
state(11, 4); choose(3); (t / "ch").write_text("11\n"); (t / "newcfg").touch(); s = time.time()
ok(hs("channel", "3").returncode == 0 and "Channel=3," in (t / "cfg").read_text() and time.time() - s < 5, "waits for the unit's new hotspot"); (t / "newcfg").unlink()
choose(1, 20)
# the watcher follows a change
(t / "pw").write_text("first pass\n"); cfg("first pass")
state(11, 4)
w = subprocess.Popen([exe, "watch"])
def until(v):
    e = time.time() + 12
    while time.time() < e:
        if key.exists() and key.read_text() == v: return True
        time.sleep(.2)
    return False
try:
    ok(until("first pass"), "watch finds it")
    e = time.time() + 15
    while time.time() < e and is_() != "1 0": time.sleep(.2)
    ok(is_() == "1 0", "watch sets channel and width"); state(11, 4); (t / "pw").write_text("second pass\n"); cfg("second pass", ssid="Other name"); ok(until("second pass"), "watch follows a change")
    e = time.time() + 15
    while time.time() < e and is_() != "1 0": time.sleep(.2)
    ok(is_() == "1 0", "and again when the unit starts its hotspot anew")
    time.sleep(.5); ok((t / "paged").read_text() == "x\nx\n", "the page's values follow")
finally: w.kill(); w.wait()
log = (t / "wlaa_hotspot.log").read_text()
ok(not any(s in log for s in ("first pass", "second pass", "s3cret", "the new one", "typed in it", SSID, A, B2, "MIB-")), "nothing secret in the log")
print("wlaa_hotspot test:", n, "ok")
