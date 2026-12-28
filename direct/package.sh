#!/bin/bash
# direct/package.sh <new card folder>: the test card, from build/aabt (build.sh).
set -euo pipefail
H=$(cd "$(dirname "$0")" && pwd); R=$(dirname "$H"); O=$1
[ ! -e "$O" ] || { echo "use a new folder"; exit 1; }
mkdir -p "$O/direct/options, move the file up one folder"; cp -R "$H"/card/* "$O/direct/"
cp "$R/build/aabt/libwlaa_direct.so" "$R/build/aabt/devu-wlaa.so" "$R/scripts/lib_app_mount.sh" "$O/direct/"
python3 -I "$R/tools/exe_check.py" "$O/direct/libwlaa_direct.so" "$O/direct/devu-wlaa.so"
printf 'LIB_SIZE=%d\nDRV_SIZE=%d\n' "$(wc -c < "$O/direct/libwlaa_direct.so")" "$(wc -c < "$O/direct/devu-wlaa.so")" > "$O/direct/SIZES"
printf 'While this file is in the direct folder, the software update from this card REMOVES Direct.\r\n' > "$O/direct/options, move the file up one folder/UNINSTALL.txt"
cp "$H/README.txt" "$O/README.txt"
: > "$O/Swdlautorun.txt"
python3 "$R/tools/check_scripts.py" "$H/card"
python3 "$R/tools/unit_shell_lint.py" "$H/card"
python3 "$R/tools/unit_tool_options.py" "$H/card"
CARD_PKG=direct CARD_NAME=Direct python3 "$R/make_metainfo.py" "$O" "$(date +%y%m%d%H%M)"
