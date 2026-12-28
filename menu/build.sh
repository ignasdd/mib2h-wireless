#!/bin/bash
# Builds and tests chrzanowy's menu part for every train in menu/trains.json, five at a time, and
# puts the builds the card needs (eu.jar, us.jar, old.jar) into build/menu/.
#   CHRZ=<checkout at a1b9937> EXT=<chrzanowy/mhi2-aid-carplay ui/src/com/pmcp/ui/ext> \
#   ASM_DIR=<asm 9.7 jars> menu/build.sh <list: train, converted lsd.jar>
# The converted jars are firmware: they and the results never go into this repository.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"; LIST=$1
: "${CHRZ:?}" "${EXT:?}" "${ASM_DIR:?}"
[ "$(git -C "$CHRZ" rev-parse --short=7 HEAD)" = a1b9937 ] || { echo "CHRZ is not at a1b9937"; exit 1; }
W="$ROOT/build/menu_work.$(date +%s)"; mkdir -p "$W/src" "$W/log" "$ROOT/build/menu"
git -C "$CHRZ" archive HEAD hmi firmware test/fixtures LICENSE | tar -x -C "$W/src"
python3 -I "$ROOT/menu/change.py" "$W/src"
export W PMCP_EXT_SRC=$EXT ASM_DIR WL_STAMP=${WL_STAMP:-$(date +%Y%m%d%H%M)}
xargs -P 5 -L 1 bash -c 'WLCP_FIRMWARE=$0 bash "$W/src/hmi/build.sh" "$1" "$W/$0" > "$W/log/$0.log" 2>&1 && echo "ok $0" || { echo "FAILED $0"; tail -5 "$W/log/$0.log"; exit 1; }' < "$LIST"
python3 -I - "$ROOT" "$W" <<'PY'
import hashlib, json, os, shutil, sys, zipfile
root, w = sys.argv[1:]
trains, same = json.load(open(root + "/menu/trains.json")), {}
for t, v in sorted(trains.items()):
    z = zipfile.ZipFile("%s/%s/pmcp-wl.jar" % (w, t))
    names = [n for n in sorted(z.namelist()) if not n.startswith("META-INF")]
    h = hashlib.sha256(b"".join(n.encode() + z.read(n) for n in names)).hexdigest()
    if same.setdefault(v["build"], (h, t))[0] != h:
        sys.exit("%s differs from %s: they need builds of their own" % (t, same[v["build"]][1]))
for b in ("eu", "us", "old"):
    shutil.copy("%s/%s/pmcp-wl.jar" % (w, same[b][1]), "%s/build/menu/%s.jar" % (root, b))
print("%d trains, %d builds" % (len(trains), len(same)))
PY
