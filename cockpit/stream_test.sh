#!/bin/bash
# The whole way of the cockpit's picture, on a PC: the receiver project's made-up iPhone sends an encrypted stream, its
# own receiving part takes it, our hand-over gives it to a reader where the cluster map's player listens.
#   stream_test.sh <source tree made by cockpit/build.sh> <H.264 file> [folder with libsodium built for this PC]
set -eu
SRC=$1 REF=$2; T=$(mktemp -d); trap 'kill $D 2>/dev/null; rm -rf "$T"' EXIT; D=
K=5f1e2d3c4b5a69788796a5b4c3d2e1f00f1e2d3c4b5a69788796a5b4c3d2e1f0; P=$((40000 + RANDOM % 20000))
# the test program takes a clock function and a default from headers that our part does without
make -s -C "$SRC/cluster" OUT="$T/b" CFLAGS="-O2 -g -DCLUSTER_OWNER_IDLE_MS=5000 -include $SRC/cluster/vendor/pmcp-contract/pmcp_most_producer.h" ${3:+SODIUM="$3"} "$T/b/wlcp-cluster" "$T/b/fakephone"
cat > "$T/c.conf" <<C
listen = 127.0.0.1:$P
stream_key = $K
log_path = $T/log
log_floor_kb = 0
pid_path = $T/pid
most_src_dir = $T
ring_path = $T/state
idr_path = $T/not-used
owner_idle_ms = 600000
C
"$T/b/wlcp-cluster" -c "$T/c.conf" & D=$!
sleep 1
python3 -I - "$T" "$REF" "$P" "$K" <<'PY'
import re, socket, subprocess, sys, time
t, ref, port, key = sys.argv[1:]
def units(b):       # NAL units without their start codes; the access unit delimiter (9) is not picture data
    return [u for u in (x.rstrip(b"\0") for x in re.split(rb"\x00\x00\x01", b)) if u and u[0] & 31 != 9]
def run(late):
    ph = subprocess.Popen([t + "/b/fakephone", port, key, ref, "--fps", "30", "--hold-ms", "500"], stdout=subprocess.DEVNULL)
    if late:
        time.sleep(late)
    end, s = time.time() + 5, None
    while s is None:
        try:
            s = socket.create_connection(("127.0.0.1", 19820), 1)
        except OSError:
            if time.time() > end:
                sys.exit("nothing listens on 19820")
            time.sleep(.02)
    got, s2 = b"", s.settimeout(3)
    state = ""
    while True:
        try:
            b = s.recv(65536)
        except socket.timeout:
            break
        if not b:
            break
        got += b
        state = open(t + "/state").read().strip() or state
        if ph.poll() is not None and not b:
            break
    ph.wait()
    return units(got), state
want = units(open(ref, "rb").read())
pic = lambda us: [u for u in us if u[0] & 31 in (1, 5)]
first, state = run(0)
assert state == "streaming", state
assert [u[0] & 31 for u in first[:3]] == [7, 8, 5], "not SPS, PPS, picture first"
# the made-up phone sends a complete picture every 30 and ignores requests (cockpit_test.c checks that we ask)
assert len(pic(first)) in (30, 60, 90) and pic(first) == pic(want)[-len(pic(first)):], "pictures differ: %d of %d" % (len(pic(first)), len(pic(want)))
late, _ = run(1.3)  # a player that comes late starts at the next complete picture
assert [u[0] & 31 for u in late[:3]] == [7, 8, 5] and pic(late) == pic(want)[-len(pic(late)):] and 20 < len(pic(late)) < 90, "late player"
print("STREAM_OK %d pictures as sent; a late player starts at a complete one (%d)" % (len(pic(first)), len(pic(late))))
PY
