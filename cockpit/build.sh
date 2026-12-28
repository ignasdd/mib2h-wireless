#!/bin/bash
# The CarPlay receiver with our cockpit hand-over: chrzanowy/mhi2-wireless-carplay at the pinned commit, with
# cluster/src/cluster_producer.[ch] replaced by ours. Its own build script does the rest (twice; both must be the same).
#   bash cockpit/build.sh <clone of that project> <new folder> [folder with its three source archives]
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); SRC=$1 OUT=$2 DL=${3:-}
PIN=a1b9937
[ ! -e "$OUT" ] || { echo "$OUT exists"; exit 1; }
git -C "$SRC" rev-parse -q --verify "$PIN^{commit}" > /dev/null || { echo "commit $PIN is not in $SRC"; exit 1; }
mkdir -p "$OUT/src"
git -C "$SRC" archive "$PIN" | tar -x -C "$OUT/src"
cp "$H/cluster_producer.c" "$H/cluster_producer.h" "$OUT/src/cluster/src/"
if [ -n "$DL" ]; then
    mkdir -p "$OUT/src/pairing/build/dl" "$OUT/src/audio/build/dl"
    cp "$DL"/libsodium-*.tar.gz "$OUT/src/pairing/build/dl/"; cp "$DL"/opus-*.tar.gz "$DL"/faad2-*.tar.gz "$OUT/src/audio/build/dl/"
fi
bash "$OUT/src/airplayd/build.sh" "$OUT/airplayd"
