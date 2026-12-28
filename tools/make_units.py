#!/usr/bin/env python3
"""Which trains can the card be offered to? Read from unpacked factory firmware, nothing guessed.

    python3 -I tools/make_units.py --tools DIR UNPACKED GOLF [--write]

UNPACKED: one folder per firmware (<TRAIN>_MU<nnnn>/ with pkg/, info.txt), GOLF: the name of the folder of the
car-tested train. --tools: the folder with qnx6.py, qnx_ifs.py and lzoz.py (mib-cluster-map's tools/).
Firmware stays outside this repository; only names, sizes, addresses and ports are written.

A train is taken only when ALL of these hold:
  usb        its USB system's own driver is the car-tested train's, byte for byte (but for the load address the
             image builder fills in): the interface our driver uses is then the same one
  btstack    every function is found in exactly one place (btstack_find.py), and the car's own address too
  hotspot    start-ap.sh is the same file, uaputl and the settings tool are there, the interface is uap0,
             the car's own Wi-Fi is mlan0
  firewall   the factory rules let a phone on the hotspot reach the port we listen on (7501, or else 49152)
  phone      the unit has the Android Auto program, and smartphone_integrator watches /dev/io-usb/io-usb
With --write: card/units/<train>.conf for each (TESTED=no) and btstacks_auto.h. A .conf with TESTED=yes is kept.
"""
import argparse
import glob
import hashlib
import os
import re
import struct
import sys
from concurrent.futures import ProcessPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import btstack_find as bf  # noqa: E402

USB_DRIVER = "devu-tegra3-ehci-arc.so"
ADDRESS_AT = 0x1b4c            # the car's own Bluetooth address inside the exported record "bt" (btstacks.h: own)


# CarPlay's picture on the main screen: width, height, and the same in mm, as the train's own menu software hands
# them to the factory CarPlay (carplay.target.ASLHandler.sendStartService). iOS draws larger on a "smaller" screen.
# Newer trains: mm = pixels * 0.1631 (9.2" screen) or * 0.2178 (8"), cut to whole mm; older ones: 174 x 105, fixed.
# The menu software knows a 6.5" screen too (0.177); which one a car has is only seen in the car.
PICTURE = {}
for size, trains in {
    (1264, 640, 206, 104): "CN_VW48X_P0841 CN_VW48X_P1102 ER_SKG13_P4518 ER_SKG13_P4526 ER_VWG13_P4521 US_VWG13_P3659",
    (800, 480, 174, 104): "ER_SEG11_K4522 ER_SEG11_P4193 ER_SEG11_P4517 ER_SEG11_P4709",
    (800, 480, 174, 105): "CN_VW48X_P0627 ER_SEG11_P3302 ER_SKG11_K3333 ER_SKG11_K3343 ER_VWG11_K3332 ER_VWG11_K3342 "
                          "ER_VWG11_P3301",
}.items():
    for name in trains.split():
        PICTURE["MHI2_" + name] = size


# CarPlay's menu part (menu/): which build fits. The ports are ours on every train (card/cp/ports.sh); the
# class it replaces and the 20 it relies on were compared in all 17 trains that have them (menu/README.md).
MENU = {}
for build, trains in {
    "eu": "CN_VW48X_P0841 CN_VW48X_P1102 ER_SEG11_K4522 ER_SEG11_P4193 ER_SEG11_P4517 ER_SEG11_P4709 ER_SKG13_P4518 "
          "ER_SKG13_P4526 ER_VWG13_P4521",
    "us": "US_VWG13_P3659",
    "old": "CN_VW48X_P0627 ER_SEG11_P3302 ER_SKG11_K3333 ER_SKG11_K3343 ER_VWG11_K3332 ER_VWG11_K3342 ER_VWG11_P3301",
}.items():
    for name in trains.split():
        MENU["MHI2_" + name] = build


def menu(train, port, lsd):
    if train not in MENU:
        return ""
    assert lsd, "%s: size of lsd.jxe not found" % train
    return "CP_MENU=%s\nLSD_SIZE=%d\n" % (MENU[train], lsd)


# Four trains have this older driver file in the boot image, but their start script loads the newer one (tegra3-ehci-arc, build 881,
# the known train's) from /mnt/app. What counts is io-usb, which our driver talks to: accepted only beside a known io-usb.
OLDER_DRIVER = ("devu-ehci-arc.so", "88b9ef11")


def picture(train):
    if train not in PICTURE:
        return ""
    return "CP_WIDTH=%d\nCP_HEIGHT=%d\nCP_WIDTH_MM=%d\nCP_HEIGHT_MM=%d\n" % PICTURE[train]


def headers(d):
    ph, = struct.unpack_from("<I", d, 28)
    n, = struct.unpack_from("<H", d, 44)
    return ph, [struct.unpack_from("<8I", d, ph + 32 * i) for i in range(n)]


def same_code_id(d):
    b = bytearray(d)
    ph, seg = headers(d)
    for i in range(len(seg)):
        b[ph + 32 * i + 12:ph + 32 * i + 16] = b"\0" * 4
    return hashlib.sha256(b).hexdigest()


def exported(d, want):
    _, seg = headers(d)
    def off(a):
        return next(a - s[2] + s[1] for s in seg if s[0] == 1 and s[2] <= a < s[2] + s[4])
    dyn = next(s for s in seg if s[0] == 2)
    tag = {}
    for q in range(dyn[1], dyn[1] + dyn[4], 8):
        t, v = struct.unpack_from("<iI", d, q)
        if t == 0:
            break
        tag.setdefault(t, v)
    count, = struct.unpack_from("<I", d, off(tag[4]) + 4)
    for i in range(1, count):
        nm, v, _, _, _, sx = struct.unpack_from("<IIIBBH", d, off(tag[6]) + 16 * i)
        o = off(tag[5]) + nm
        if sx and d[o:d.index(b"\0", o)] == want:
            return v
    return 0


def movw(w):
    return (w & 0x0ff00000) == 0x03000000 and (w >> 4 & 0xf000 | w & 0xfff)


def address_user(words):
    """The function that compares a phone's address with the car's own: 16 instructions from its start, for every
    place that uses ADDRESS_AT. The known build has one."""
    at = [i for i, w in enumerate(words) if movw(w) == ADDRESS_AT and (w & 0x0ff00000) == 0x03000000]
    return [tuple(bf.shape(w) if k != i else w for k, w in enumerate(words[i - 5:i + 11], i - 5)) for i in at]


def first(t, pattern):
    return sorted(p for p in glob.glob(t + "/pkg/**/" + pattern, recursive=True) if os.path.isfile(p))


def facts(job):
    t, tools, work = job
    sys.path.insert(0, tools)
    import qnx6
    import qnx_ifs
    r = {"dir": os.path.basename(t)}
    m = re.search(r"^train\s+(\S+)", open(t + "/info.txt").read(), re.M)
    r["train"] = re.sub(r"_[0-9]$", "", m.group(1).upper()) if m else ""
    st = sorted(glob.glob(t + "/*/stage2.ifs"))
    if st:
        i = qnx_ifs.Ifs(open(st[-1], "rb").read())
        for e in i.entries:
            b = e[0].rsplit("/", 1)[-1]
            if b == "io-usb" and (e[1] & 0o170000) == 0o100000:
                r["iousb"], r["iousb_id"] = len(i.read(e[0])), same_code_id(i.read(e[0]))
            elif b == OLDER_DRIVER[0] and (e[1] & 0o170000) == 0o100000:
                r["older_driver"] = same_code_id(i.read(e[0])).startswith(OLDER_DRIVER[1])
            elif b == USB_DRIVER and (e[1] & 0o170000) == 0o100000:
                r["driver"] = same_code_id(i.read(e[0]))
            elif b == "lsd.jxe" and (e[1] & 0o170000) == 0o100000:
                r["lsd"] = len(i.read(e[0]))
    apps = first(t, "app.img")
    if apps:
        fs = qnx6.Qnx6(apps[-1])
        for key, p in (("btstack", "/eso/bin/apps/btstack"), ("startap", "/eso/telephone/start-ap.sh"), ("gal", "/eso/bin/apps/gal"),
                       ("uaputl", "/armle/sbin/uaputl"), ("pc", "/eso/bin/apps/pc"), ("cm", "/eso/bin/apps/connectionmanager")):
            try:
                d = fs.read(p)
            except Exception:
                d = None
            if not d:
                continue
            if key == "btstack":
                r["bt_file"] = os.path.join(work, r["dir"])
                open(r["bt_file"], "wb").write(d)
                r["btstack"], r["bt_id"] = len(d), hashlib.sha256(d).hexdigest()
            elif key == "startap":
                r[key] = hashlib.sha256(d).hexdigest()
            elif key == "cm":       # the hotspot setting 0x3f57b91d: movw 0xb91d, movt 0x3f57
                w = struct.unpack("<%dI" % (len(d) // 4), d[:len(d) // 4 * 4])
                r["cm"] = (any(x & 0x0fff0fff == 0x030b091d for x in w) and any(x & 0x0fff0fff == 0x03430f57 for x in w)) \
                    or struct.pack("<I", 1062713629) in d
            else:
                r[key] = len(d)
    etc = b"\n".join(open(p, "rb").read() for p in first(t, "*") if "efs-sys" in p and "/RCC/" not in p.upper())
    rules = [x for x in re.findall(rb"[\t -~]{12,}", etc) if x.startswith(b"pass in") and b"$wlan_if" in x and b" tcp " in x and b"from any" in x]
    r["ifs"] = {x.decode() for x in re.findall(rb'wlan_if\s*=\s*"(\w+)"', etc)}
    r["ports"] = [p for p, s in ((7501, b"port 7500:7501"), (49152, b"port 49152 ")) if any(s in x for x in rules)]
    r["sta"] = bool(re.search(rb'ext_if\s*=\s*"mlan0"', etc))
    r["watch"] = bool(re.search(rb'"stacks"\s*:\s*\[\s*"/dev/io-usb/io-usb:', etc))
    return r


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--tools", required=True)
    a.add_argument("--work", required=True, help="an empty folder outside the repository for the unpacked btstacks")
    a.add_argument("--write", action="store_true")
    a.add_argument("unpacked")
    a.add_argument("golf")
    o = a.parse_args()
    dirs = sorted(p for p in glob.glob(o.unpacked + "/MHI2_*") if os.path.exists(p + "/DONE"))
    with ProcessPoolExecutor(6) as ex:
        found = list(ex.map(facts, [(d, o.tools, o.work) for d in dirs]))
    golf = next(r for r in found if r["dir"] == o.golf)
    sigs = bf.signatures(golf["bt_file"])
    older = next(r for r in found if r.get("btstack") == 1830768 and r["train"].endswith("_K2570"))
    sigs2 = dict(sigs, **bf.signatures(older["bt_file"], bf.OLDER))
    usb_known = {r["iousb_id"] for r in found if r.get("driver") == golf["driver"]}
    _, _, gw = bf.load(golf["bt_file"])
    user = address_user(gw)
    assert len(user) == 1, "the address is used in %d places in the known btstack" % len(user)
    good, entries, solved = [], {}, {}
    for r in found:
        why = []
        if r.get("driver") != golf["driver"] and not (r.get("older_driver") and r["iousb_id"] in usb_known):
            why.append("the car's own USB driver is another build")
        if "btstack" not in r:
            why.append("no btstack")
        else:
            if r["bt_id"] not in solved:
                for s in (sigs, sigs2):
                    entry, va, words, hit = bf.solve(r["bt_file"], s)
                    ok = va == bf.BASE and all(len(h) == 1 for h in hit.values()) and bf.in_place(hit)
                    if ok:
                        break
                bt = exported(open(r["bt_file"], "rb").read(), b"bt")
                adr = ADDRESS_AT if bt and address_user(words).count(user[0]) == 1 else 0
                solved[r["bt_id"]] = (entry, words, hit, adr) if ok else None
            if not solved[r["bt_id"]]:
                why.append("btstack not solved")
            elif not solved[r["bt_id"]][3]:
                why.append("own Bluetooth address not found")
        if r.get("startap") != golf["startap"] or "uaputl" not in r or "pc" not in r or r["ifs"] != {"uap0"} or not r["sta"]:
            why.append("other hotspot")
        if not r["ports"]:
            why.append("no open port")
        if "gal" not in r:
            why.append("no Android Auto program")
        elif not r["watch"]:
            why.append("USB not watched")
        if not r["train"]:
            why.append("no train name")
        print("%-34s %-4s io-usb %-7s btstack %-8s port %-6s %s%s" % (r["dir"], "yes" if not why else "no", r.get("iousb"), r.get("btstack"),
              r["ports"][0] if r["ports"] else "-", ", ".join(why), "" if r.get("cm") else " [hotspot setting not seen in connectionmanager]"))
        if not why:
            good.append(r)
            entry, words, hit, adr = solved[r["bt_id"]]
            key = (entry, tuple((bf.BASE + 4 * hit[n][0], tuple(words[hit[n][0]:hit[n][0] + 4])) for n in bf.NAMES))
            e = entries.setdefault(key, {"adr": set(), "names": set()})
            e["adr"].add(adr)
            e["names"].add(r["train"])
    for e in entries.values():         # the library picks by the key: two places for one key would be a guess
        assert len(e["adr"]) == 1, "same functions, two places for the address: %s" % sorted(e["names"])
    print("%d of %d firmwares, %d trains, %d btstack entries" % (len(good), len(found), len({r["train"] for r in good}), len(entries)))
    if not o.write:
        return 0
    with open(os.path.join(ROOT, "btstacks_auto.h"), "w") as f:
        f.write("/* Written by tools/make_units.py from factory firmware. Don't edit. None of these has run in a car. */\n")
        for (entry, fn), e in sorted(entries.items(), key=lambda x: min(x[1]["names"])):
            if golf["train"] in e["names"]:
                continue               # btstacks.h has it
            names = sorted(e["names"])
            f.write('    { "%s%s", %#x, {\n' % (names[0], " and %d more" % (len(names) - 1) if len(names) > 1 else "", entry))
            for n, (ad, w) in zip(bf.NAMES, fn):
                f.write("        [%s] = { %#x, { %s } },\n" % (n, ad, ", ".join("0x%08x" % x for x in w)))
            f.write("    }, %#x },\n" % next(iter(e["adr"])))
    sizes = {}
    for r in good:
        sizes.setdefault(r["train"], set()).add((r["btstack"], r["iousb"], r["ports"][0], r.get("lsd")))
    for t, s in sorted(sizes.items()):
        assert len(s) == 1, "%s: two firmwares with other sizes" % t
        p = os.path.join(ROOT, "card", "units", t + ".conf")
        if os.path.exists(p) and "TESTED=yes" in open(p).read():
            continue
        bt, usb, port, lsd = next(iter(s))
        with open(p, "w") as f:
            f.write("# Written by tools/make_units.py from factory firmware: no car has run it. See PORTING.md.\n"
                    "TRAIN=%s\nTESTED=no\nBTSTACK_SIZE=%d\nIOUSB_SIZE=%d\nUSB_NODE=/dev/io-usb/io-usb\n"
                    "AP_IF=uap0\nAP_PORT=%d\nSTA_IF=mlan0\n%s" % (t, bt, usb, port, picture(t) + menu(t, port, lsd)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
