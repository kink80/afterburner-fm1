#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-only
# Exercise the hardware profile and actual package without any MIDI access.
set -eu
cd "$(dirname "$0")/.."
out=build/device-tests
mkdir -p "$out"
CC=${CC:-cc}
PYTHON=${PYTHON:-python3}
for t in spt_test spt_store_test spt_ui_test; do
    "$CC" -O1 -Wno-unused-function -include firmware/src/strudel_device.h \
        -Ibuild/gen -Ifirmware/src tests/$t.c -o "$out/$t" -lm
    "$out/$t"
done
"$CC" -O1 -Wno-unused-function -DTEST_PANEL_RESTORE -include firmware/src/strudel_device.h \
    -Ibuild/gen -Ifirmware/src tests/spt_store_test.c -o "$out/panel_restore" -lm
"$out/panel_restore"
"$CC" -O2 -Wall -fsanitize=undefined tests/wide_test.c -o "$out/wide_test"
"$out/wide_test"
"$CC" -O1 -DOWN_PKG=1 -o "$out/ota_test" tests/ota_test.c
"$out/ota_test" build/felucca.fwsc
head -c 200000 build/felucca.bin > "$out/old_app.bin"
"$PYTHON" tools/fm1pkg_make.py "$out/old_app.bin" build/loader/ota.bin "$out/old.fwsc" >/dev/null
"$CC" -O1 -o "$out/ldr_test" tests/ldr_test.c
"$out/ldr_test" "$out/old.fwsc" build/felucca.fwsc
"$PYTHON" tests/install_test.py
"$PYTHON" -c 'from tools.fm1_install import load_package; print("Accepted package", load_package("build/felucca.fwsc",False)[0])'
"$PYTHON" tests/target_budget.py
