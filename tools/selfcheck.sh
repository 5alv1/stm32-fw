#!/bin/sh
# selfcheck.sh - everything that can be verified without hardware.
#
#   tools/selfcheck.sh            all checks, both toolchains if installed
#   TOOLCHAINS=clang tools/selfcheck.sh
#
# 1. every board (and TZ variants) builds with no warnings
# 2. vector tables: console IRQ slot -> its handler, Reset, SysTick, stack
# 3. TrustZone: SG veneers in NSC, BXNS returns, BLXNS world switch
# 4. drivers: tests/host/ run on the PC
# 5. clangd --check: zero diagnostics on every .c/.h (skipped without clangd)
set -eu
cd "$(dirname "$0")/.."

fail=0
bad() { echo "  FAIL $*"; fail=1; }

if [ -z "${TOOLCHAINS:-}" ]; then
    TOOLCHAINS=""
    command -v "${ARM_GCC_PREFIX:-arm-none-eabi-}gcc" >/dev/null 2>&1 && TOOLCHAINS="gcc"
    command -v clang >/dev/null 2>&1 && command -v ld.lld >/dev/null 2>&1 && TOOLCHAINS="$TOOLCHAINS clang"
fi
[ -n "$TOOLCHAINS" ] || { echo "no toolchain found"; exit 1; }

boards=$(ls boards)
echo "== build (${TOOLCHAINS# })"
for tc in $TOOLCHAINS; do
    for b in $boards; do
        for tz in 0 1; do
            if [ "$tz" = 1 ] && ! make -s BOARD="$b" TZ=1 info >/dev/null 2>&1; then continue; fi
            log=$(make -s -B BOARD="$b" TOOLCHAIN="$tc" TZ="$tz" BUILD_DIR="build/selfcheck-$tc" 2>&1) || { bad "$tc $b TZ=$tz"; echo "$log" | grep -m5 -i error || true; continue; }
            if echo "$log" | grep -q "warning:"; then bad "$tc $b TZ=$tz has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   $tc $b TZ=$tz"; fi
        done
    done
done

tc=${TOOLCHAINS##* }
case $tc in clang) NM=llvm-nm; OBJDUMP=llvm-objdump; OBJCOPY=llvm-objcopy ;;
            *) NM=${ARM_GCC_PREFIX:-arm-none-eabi-}nm; OBJDUMP=${ARM_GCC_PREFIX:-arm-none-eabi-}objdump; OBJCOPY=${ARM_GCC_PREFIX:-arm-none-eabi-}objcopy ;; esac

# Every driver API on every board: macros nobody expands are never compiled.
echo "== driver smoke test (${TOOLCHAINS# })"
for tc_s in $TOOLCHAINS; do
    for b in $boards; do
        for tz in 0 1; do
            if [ "$tz" = 1 ] && ! make -s BOARD="$b" TZ=1 info >/dev/null 2>&1; then continue; fi
            log=$(make -s -B BOARD="$b" TOOLCHAIN="$tc_s" TZ="$tz" APP_SRCS=tests/hal_smoke.c EXTRA_CFLAGS=-DFW_DMA_IGNORE_USES BUILD_DIR="build/selfcheck-smoke" 2>&1) || { bad "$tc_s $b TZ=$tz smoke"; echo "$log" | grep -m5 -i error || true; continue; }
            if echo "$log" | grep -q "warning:"; then bad "$tc_s $b TZ=$tz smoke has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   $tc_s $b TZ=$tz"; fi
            # The timer driver's weak handler must have beaten the weak alias in
            # vectors.c (it depends on link order).
            elf="build/selfcheck-smoke/$b/app.elf"
            [ "$tz" = 1 ] && elf="build/selfcheck-smoke/$b/nonsecure.elf"
            $NM "$elf" | awk '$3 == "Default_Handler" { d = $1 }
                              $3 ~ /^TIM1_([A-Z0-9_]*_)?UP[A-Z0-9_]*_IRQHandler$/ { t = $1 }
                              END { exit !(t != "" && t != d) }' || bad "$tc_s $b TZ=$tz: TIM1 vector is not the driver's handler"
        done
    done
done

# Driver logic, run on the PC against each board's device header.
echo "== driver tests (host)"
for b in $boards; do
    log=$(make -s BOARD="$b" BUILD_DIR=build/selfcheck-host host-test 2>&1) || { bad "host test $b"; echo "$log" | grep -m8 -E 'error|failed|sim:' || true; continue; }
    if echo "$log" | grep -q "warning:"; then bad "host test $b has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   $b"; fi
done

# Clock trees other than the boards' defaults: the drivers' compile-time
# arithmetic and clock_init() itself, then settings that must be refused.
echo "== clock configurations"
hse="-DCFG_CLK_SRC=CLK_SRC_HSE"
for cfg in "nucleo_l552ze_q -DCFG_SYSCLK_HZ=8000000u" \
           "nucleo_g564re -DCFG_SYSCLK_HZ=32000000u" \
           "nucleo_l552ze_q -DCFG_SYSCLK_HZ=16000000u" \
           "nucleo_l552ze_q -DCFG_SYSCLK_HZ=24000000u" \
           "nucleo_l552ze_q -DCFG_SYSCLK_HZ=110000000u" \
           "nucleo_g564re $hse -DCFG_SYSCLK_HZ=160000000u" \
           "nucleo_g564re $hse -DCFG_SYSCLK_HZ=280000000u" \
           "nucleo_f401re $hse"; do
    b=${cfg%% *} flags=${cfg#* }
    log=$(make -s -B BOARD="$b" APP_SRCS=tests/hal_smoke.c BUILD_DIR=build/selfcheck-clock EXTRA_CFLAGS="$flags -DFW_DMA_IGNORE_USES" all 2>&1 &&
          make -s BOARD="$b" BUILD_DIR=build/selfcheck-clock EXTRA_CFLAGS="$flags" host-test 2>&1) ||
        { bad "clock $cfg"; echo "$log" | grep -m8 -E 'error|failed|sim:' || true; continue; }
    if echo "$log" | grep -q "warning:"; then bad "clock $cfg has warnings"; else echo "  ok   $cfg"; fi
done
# Refused, and with the reason: "settings|expected message".
for case in "nucleo_l552ze_q -DCFG_SYSCLK_HZ=120000000u|above 110 MHz" \
            "nucleo_g564re -DCFG_SYSCLK_HZ=300000000u|above 280 MHz" \
            "nucleo_l552ze_q -DCFG_CLK_SRC=CLK_SRC_HSE|this board has no HSE" \
            "nucleo_f030r8 -DCFG_TICK_HZ=10000u|CFG_TICK_HZ must divide 1000" \
            "nucleo_f030r8 -DCFG_TICK_HZ=300u|CFG_TICK_HZ must divide 1000" \
            "nucleo_f030r8 -DSMOKE_USB|no USB device driver for this chip" \
            "nucleo_f401re -DSMOKE_USB|USB needs CFG_CLK_SRC=CLK_SRC_HSE" \
            "nucleo_f030r8 -DSMOKE_RNG|this chip has no random number generator" \
            "nucleo_l552ze_q -DSMOKE_RNG -DCFG_SYSCLK_HZ=24000000u|the RNG needs HCLK above 26 MHz" \
            "nucleo_l552ze_q -DSMOKE_USB -DCFG_SYSCLK_HZ=16000000u|USB needs HCLK above 26 MHz" \
            "nucleo_f030r8 -DSMOKE_DAC|this chip has no DAC" \
            "nucleo_f030r8 -DSMOKE_HASH|this chip has no hash unit" \
            "nucleo_f401re -DSMOKE_BAUD=1200u|baud rate not reachable" \
            "nucleo_f030r8 -DCFG_CONSOLE_BAUD=600u|console baud rate not reachable" \
            "nucleo_l552ze_q -DCFG_CONSOLE_BAUD=30000000u|console baud rate not reachable"; do
    cfg=${case%|*} msg=${case#*|}
    b=${cfg%% *} flags=${cfg#* }
    app=
    case $flags in *SMOKE_*) app="APP_SRCS=tests/hal_smoke.c" flags="$flags -DFW_DMA_IGNORE_USES" ;; esac
    if log=$(make -s -B BOARD="$b" BUILD_DIR=build/selfcheck-clock $app EXTRA_CFLAGS="$flags" all 2>&1); then
        bad "$cfg was accepted"
    elif echo "$log" | grep -q "$msg"; then
        echo "  ok   refused: $cfg"
    else
        bad "$cfg refused without '$msg'"
    fi
done

# TrustZone: an interrupt the non-secure image does not own is a build error.
echo "== TrustZone interrupt lists"
tz_irq() { # board case flags expected-message ("" = must build); uses $tc_i
    log=$(make -s -B BOARD="$1" TOOLCHAIN="$tc_i" TZ=1 APP_SRCS=tests/tz_irq.c EXTRA_CFLAGS="-DCASE=$2 -DFW_DMA_IGNORE_USES $3" BUILD_DIR=build/selfcheck-tzirq all 2>&1) && built=1 || built=0
    if [ -z "$4" ]; then
        if [ "$built" = 1 ] && ! echo "$log" | grep -q "warning:"; then echo "  ok   $tc_i $1 case $2 builds"
        else bad "$tc_i $1 TZ interrupt case $2"; echo "$log" | grep -m5 -E 'error|warning:' || true; fi
    elif [ "$built" = 0 ] && echo "$log" | grep -q "$4"; then echo "  ok   $tc_i $1 case $2 unlisted: refused"
    else bad "$tc_i $1 TZ interrupt case $2 not refused"; fi
}
for tc_i in $TOOLCHAINS; do
    for b in $boards; do
        make -s BOARD="$b" TZ=1 info >/dev/null 2>&1 || continue
        for c in 1 2 3 4; do
            tz_irq "$b" "$c" "" "this interrupt is secure"
            tz_irq "$b" "$c" "-include tests/tz_irq_list.h" ""
        done
        tz_irq "$b" 5 "" ""
        tz_irq "$b" 1 -DSOURCE_LIST "define CFG_TZ_NS_IRQS in app/config.h"
        # The secure image really hands the listed lines over: it differs.
        d=build/selfcheck-tzirq/$b
        for l in "" "-include tests/tz_irq_list.h"; do
            make -s -B BOARD="$b" TOOLCHAIN="$tc_i" TZ=1 EXTRA_CFLAGS="$l -DFW_DMA_IGNORE_USES" BUILD_DIR=build/selfcheck-tzirq "$d/secure.elf" "$d/secure_phys.hex" >/dev/null 2>&1 || bad "$tc_i $b: secure image with list '$l'"
            cp "$d/secure_phys.hex" "build/selfcheck-tzirq/${l:+listed}plain.hex" 2>/dev/null || true
        done
        if cmp -s build/selfcheck-tzirq/plain.hex build/selfcheck-tzirq/listedplain.hex; then bad "$tc_i $b: secure image ignores CFG_TZ_NS_IRQS"
        else echo "  ok   $tc_i $b: secure image hands the listed interrupts over"; fi
        rm -f build/selfcheck-tzirq/*.hex
    done
done

# The USB echo program, on every board that has the controller.
echo "== USB echo program"
for tc_u in $TOOLCHAINS; do
    for u in "nucleo_l552ze_q 1" "nucleo_l552ze_q 0" "nucleo_g564re 1" "nucleo_g564re 0" "nucleo_f401re 0 -DCFG_CLK_SRC=CLK_SRC_HSE"; do
        set -- $u
        log=$(make -s -B BOARD="$1" TOOLCHAIN="$tc_u" TZ="$2" APP_SRCS=tests/usb_echo.c EXTRA_CFLAGS="${3:-}" BUILD_DIR=build/selfcheck-usb 2>&1) || { bad "$tc_u $1 TZ=$2 usb_echo"; echo "$log" | grep -m5 -i error || true; continue; }
        if echo "$log" | grep -q "warning:"; then bad "$tc_u $1 TZ=$2 usb_echo has warnings"; else echo "  ok   $tc_u $1 TZ=$2"; fi
    done
done

# The hash known-answer program, on every board that has the hash unit.
echo "== hash known answers"
for tc_h in $TOOLCHAINS; do
    for u in "nucleo_l552ze_q 1" "nucleo_l552ze_q 0" "nucleo_g564re 1" "nucleo_g564re 0"; do
        set -- $u
        log=$(make -s -B BOARD="$1" TOOLCHAIN="$tc_h" TZ="$2" APP_SRCS=tests/hash_kat.c BUILD_DIR=build/selfcheck-kat 2>&1) || { bad "$tc_h $1 TZ=$2 hash_kat"; echo "$log" | grep -m5 -i error || true; continue; }
        if echo "$log" | grep -q "warning:"; then bad "$tc_h $1 TZ=$2 hash_kat has warnings"; else echo "  ok   $tc_h $1 TZ=$2"; fi
    done
done

# CFG_DMA_USES: lists that must build, and mistakes that must be named.
echo "== DMA channel lists"
dma_list() { # board case expected-message ("" = must build)
    log=$(make -s -B BOARD="$1" APP_SRCS=tests/dma_uses.c EXTRA_CFLAGS="-DCASE=$2" BUILD_DIR=build/selfcheck-dma all 2>&1) && built=1 || built=0
    if [ -z "$3" ]; then
        if [ "$built" = 1 ] && ! echo "$log" | grep -q "warning:"; then echo "  ok   $1 case $2 builds"
        else bad "$1 DMA case $2"; echo "$log" | grep -m5 -E 'error|warning:' || true; fi
    elif [ "$built" = 0 ] && echo "$log" | grep -q "$3"; then echo "  ok   $1 case $2 refused: $3"
    else bad "$1 DMA case $2 not refused with: $3"; fi
}
for b in $boards; do dma_list "$b" 1 "UART_USART1_RX is not in CFG_DMA_USES"; done
dma_list nucleo_f030r8 2 "DMA clash: SPI_SPI1_RX"
dma_list nucleo_f401re 3 "DMA clash: UART_USART6_TX"
dma_list nucleo_g071rb 2 ""
dma_list nucleo_l552ze_q 2 ""
dma_list nucleo_g564re 2 ""
dma_list nucleo_g071rb 4 "more transfers than the chip has DMA channels"

echo "== vector tables ($tc)"
for b in $boards; do
    python3 -I tools/check_vectors.py "$b" "build/selfcheck-$tc/$b/app.elf" "$NM" "$OBJCOPY" || fail=1
done

echo "== TrustZone ($tc)"
for b in $boards; do
    d="build/selfcheck-$tc/$b"
    [ -f "$d/secure.elf" ] || continue
    dis=$($OBJDUMP -d "$d/secure.elf")
    echo "$dis" | grep -q "sg$\|sg\b" && echo "  ok   $b: SG veneers present" || bad "$b: no SG veneers"
    echo "$dis" | grep -q "bxns" && echo "  ok   $b: BXNS returns" || bad "$b: no BXNS"
    echo "$dis" | grep -q "blxns" && echo "  ok   $b: BLXNS world switch" || bad "$b: no BLXNS"
    [ -f "$d/secure_phys.hex" ] && echo "  ok   $b: secure_phys.hex" || bad "$b: secure_phys.hex missing"
done

# Libraries, with local git repositories standing in for the remotes: a new
# library builds on every board, and a project gets it and its dependency.
echo "== libraries"
rm -rf build/selfcheck-lib
t=build/selfcheck-lib
commit() { git -C "$1" add -A && git -C "$1" -c user.name=t -c user.email=t@t commit -qm x; }
(
    ./fw lib new $t/leaf && commit $t/leaf && ./fw lib new $t/demo &&
    echo "leaf $PWD/$t/leaf" >>$t/demo/fw.libs && commit $t/demo &&
    ./fw lib check $t/demo &&
    echo "demo $PWD/$t/demo" >$t/fw.libs &&
    python3 -I tools/libs.py --file $t/fw.libs --dir $t/libs sync &&
    make -s -B LIBS_FILE=$t/fw.libs LIBS_DIR=$t/libs BUILD_DIR=$t/out \
        APP_SRCS=$t/libs/demo/example/main.c &&
    [ -f $t/libs/leaf/src/leaf.c ] &&
    mkdir -p $t/proj/docs/hal && echo '# HAL' >$t/proj/docs/hal/index.md &&
    ./fw docs new $t/proj && grep -q 'hal/index.md' $t/proj/docs/index.md && echo "demo $PWD/$t/demo" >$t/proj/fw.libs &&
    python3 -I tools/libs.py --root $t/proj sync &&
    echo '<script>x</script> [bad](javascript:x) [next](other.md#a)' >>$t/proj/docs/index.md &&
    ./fw docs build $t/proj &&
    grep -q 'demo_poll' $t/proj/docs/html/libs/demo/API.html &&
    grep -q '^demo_poll(PIN_LED);' $t/demo/docs/API.md &&
    grep -q 'leaf_poll' $t/proj/docs/html/libs/leaf/API.html &&
    [ -f $t/proj/docs/html/libs/leaf/index.html ] &&
    grep -q 'href="other.html#a"' $t/proj/docs/html/index.html &&
    ! grep -q '<script\|href="javascript' $t/proj/docs/html/index.html &&
    [ -f $t/proj/docs/html/hal/index.html ] && [ -f $t/proj/docs/hal/index.md ] &&
    [ -z "$(git -C $t/proj/libs/demo status --porcelain)" ]
) >build/selfcheck-lib.log 2>&1 && echo "  ok   new, check, sync, dependency, docs export" ||
    { bad "libraries"; tail -15 build/selfcheck-lib.log; }
rm -f build/selfcheck-lib.log
# fw.boards: a library limited to one board is refused on the others, also
# when it only comes in as a dependency.
echo nucleo_l552ze_q >$t/libs/leaf/fw.boards
board_build() {
    make -s -B BOARD="$1" LIBS_FILE=$t/fw.libs LIBS_DIR=$t/libs BUILD_DIR=$t/out \
        APP_SRCS=$t/libs/demo/example/main.c 2>&1
}
if log=$(board_build nucleo_f030r8); then bad "fw.boards: a wrong board was accepted"
elif echo "$log" | grep -q "library 'leaf' needs board nucleo_l552ze_q"; then echo "  ok   wrong board refused"
else bad "fw.boards: refused without the reason"; echo "$log" | tail -5; fi
board_build nucleo_l552ze_q >/dev/null && echo "  ok   listed board builds" || bad "fw.boards: listed board does not build"
rm -rf build/libcheck/demo

# The docs server must refuse requests without the password, when it has one.
echo "== docs server"
python3 - <<'PY' && echo "  ok   password required, wrong one refused" || bad "docs server password"
import base64, sys, threading, urllib.error, urllib.request
sys.dont_write_bytecode = True
sys.path.insert(0, "tools")
import serve_docs
serve_docs.Handler.log_message = lambda *a: None
server = serve_docs.make_server(".", "127.0.0.1", 0, serve_docs.hash_password("secret"))
threading.Thread(target=server.serve_forever, daemon=True).start()
def status(password=None, method="GET"):
    req = urllib.request.Request(f"http://127.0.0.1:{server.server_port}/README.md", method=method)
    if password:
        req.add_header("Authorization", "Basic " + base64.b64encode(f"u:{password}".encode()).decode())
    try:
        return urllib.request.urlopen(req, timeout=10).status
    except urllib.error.HTTPError as e:
        return e.code
got = [status(), status(method="HEAD"), status("wrong"), status("secret"), status("secret"), status("wrong")]
sys.exit(0 if got == [401, 401, 401, 200, 200, 401] else f"got {got}")
PY

# Every harness builds rehosted and for every board, survives a short run, and a
# run that must fail does fail.
echo "== fuzzing harnesses"
for b in $boards; do
    log=$(./fw fuzz build -b "$b" 2>&1) || { bad "fuzz build $b"; echo "$log" | grep -m5 -i error || true; continue; }
    if echo "$log" | grep -q "warning:"; then bad "fuzz build $b has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   $b"; fi
done
for h in fuzz/*.c; do
    h=$(basename "$h" .c)
    ./fw fuzz run "$h" --runs 20000 >build/selfcheck-fuzz.log 2>&1 || { bad "fuzz run $h"; tail -5 build/selfcheck-fuzz.log; }
done
printf '#include <stdint.h>\n#include <stdlib.h>\nint LLVMFuzzerTestOneInput(const uint8_t *d, size_t n);\nint LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) { if (n > 3 && d[0] > 127) abort(); return 0; }\n' >build/selfcheck-bug.c
if gcc build/selfcheck-bug.c core/fuzz/standalone.c -o build/selfcheck-bug 2>/dev/null &&
    ! build/selfcheck-bug -artifact_prefix=build/selfcheck- -runs=10000 >/dev/null 2>&1 &&
    [ -s build/selfcheck-crash-input ]; then
    echo "  ok   standalone driver finds a planted crash and saves it"
else
    bad "standalone driver missed a planted crash"
fi
rm -f build/selfcheck-bug* build/selfcheck-fuzz.log build/selfcheck-crash-input

CLANGD=$(command -v clangd || command -v clangd-18 || command -v clangd-19 || true)
if [ -n "$CLANGD" ] && ! "$CLANGD" --version >/dev/null 2>&1; then
    # Without this, a clangd that cannot start would report no diagnostics.
    echo "== clangd"
    bad "$CLANGD does not run"
elif [ -n "$CLANGD" ]; then
    echo "== clangd ($(basename "$CLANGD"))"
    ./fw compdb >/dev/null
    n=0; total=0
    for f in $(find app core chip drivers include boards tests -name '*.[ch]' | sort); do
        total=$((total + 1))
        diag=$("$CLANGD" --check="$f" --compile-commands-dir=. 2>&1 | grep -E '^E\[[^]]*\] \[[A-Za-z_-]+\] Line' || true)
        if [ -n "$diag" ]; then n=$((n + 1)); bad "$f"; echo "$diag" | head -3; fi
    done
    [ "$n" = 0 ] && echo "  ok   $total files, 0 diagnostics"
else
    echo "== clangd: not installed, skipped"
fi

rm -rf build/selfcheck-*
[ "$fail" = 0 ] && echo "ALL CHECKS PASSED" || { echo "SOME CHECKS FAILED"; exit 1; }
