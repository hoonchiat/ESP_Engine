#!/bin/sh
# Fuzzes the code that reads data from the network. tests/fuzz.sh [seconds] [what ...]; needs clang.
# A crash prints the input as Base64 and leaves it in $TMPDIR/esp_engine_fuzz/crash-*.
set -e
cd "$(dirname "$0")/.."
seconds=${1:-20}; [ $# -gt 0 ] && shift
out=${TMPDIR:-/tmp}/esp_engine_fuzz; mkdir -p "$out"
san="-fsanitize=fuzzer,address,undefined,float-cast-overflow -fno-sanitize=function -fno-sanitize-recover=all -g -O1 -std=gnu11 -w"
sim="-D_GNU_SOURCE -DESP_ENGINE_HOST_PORT -DESP_ENGINE_BOARD_IO -DCJSON_NESTING_LIMIT=16 -include agent/sim/sdkconfig_sim.h -include stdbool.h -Iport/win/shim -Iport/win/third_party/cjson -Imain
     agent/sim/engine_sim.c main/objects.c main/expr.c main/script.c port/win/src/hwsim.c port/win/src/stubs_net.c port/win/third_party/cjson/cJSON.c"
for what in ${*:-BACNET ENGINE SCRIPT}; do (
    case $what in BACNET) src="-DESP_ENGINE_BOARD_IO -Icomponents/bacnet/include components/bacnet/*.c";; *) src=$sim;; esac
    ${CLANG:-clang} $san -DFUZZ_$what tests/fuzz.c $src -lm -o "$out/$what"
    mkdir -p "$out/corpus_$what"
    node tests/fuzz_seeds.mjs "$what" "$out/corpus_$what"
    # setlocale and the like leak nothing here; a slow input counts as a failure
    "$out/$what" -max_total_time="$seconds" -max_len=6000 -timeout=5 -rss_limit_mb=1500 -print_final_stats=1 -artifact_prefix="$out/crash-$what-" "$out/corpus_$what" > "$out/$what.log" 2>&1 \
        && echo "ok  $what: $(sed -n 's/.*number_of_executed_units: *//p' "$out/$what.log") inputs" \
        || { echo "FAIL $what"; grep -E "ERROR|runtime error|SUMMARY|Assertion|#[0-9] .*(main|components|port|agent)/" "$out/$what.log" | head -20; exit 1; }
) & pids="$pids $!"; done
bad=0; for p in $pids; do wait "$p" || bad=1; done
exit $bad
