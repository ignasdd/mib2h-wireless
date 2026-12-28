#!/bin/bash
# The cockpit hand-over (cluster_producer.c) against a made-up phone and player.
set -eu
cd "$(dirname "$0")"; T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
W="-std=c99 -D_POSIX_C_SOURCE=200809L -D_DARWIN_C_SOURCE -pedantic -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror"
S="-g -fsanitize=address,undefined"
cc $W $S -c cluster_producer.c -o "$T/p.o"
cc $S -I. cockpit_test.c "$T/p.o" -o "$T/t"
"$T/t"
