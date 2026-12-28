#!/bin/bash
# Host tests of the wireless USB driver: plain, address checker, thread checker, side by side.
cd "$(dirname "$0")" || exit 1
O=${1:-build/wlaa_test}; mkdir -p "$O"
one() {
    local f=""; [ "$1" = plain ] || f="-fsanitize=$1"
    cc -g -O1 -Wall -Wextra -Werror $f -DWLAA_DIR="\"/tmp/wlaa_test_$1\"" -DTEST_PORT="\"$2\"" -DWLAA_HOST_TEST -DD_USE="\"/tmp/wlaa_test_$1/use_direct\"" -o "$O/t_$1" wlaa_host_test.c wlaa_direct.c -lpthread &&
        perl -e 'alarm 90; exec @ARGV' "$O/t_$1"
}
one plain 17501 > "$O/plain.log" 2>&1 & a=$!
one address 17502 > "$O/address.log" 2>&1 & b=$!
one thread 17503 > "$O/thread.log" 2>&1 & c=$!
rc=0; wait $a || rc=1; wait $b || rc=1; wait $c || rc=1
for m in plain address thread; do echo "$m: $(tail -1 "$O/$m.log")"; grep -i "assert" "$O/$m.log"; grep -q "WARNING: ThreadSanitizer\|ERROR: AddressSanitizer" "$O/$m.log" && rc=1; done
exit $rc
