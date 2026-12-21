#!/bin/sh
# selfcheck.sh - everything that can be verified without hardware.
#
#   tools/selfcheck.sh            all checks, both toolchains if installed
#   TOOLCHAINS=clang tools/selfcheck.sh
#   JOBS=2 tools/selfcheck.sh     how much runs in parallel (default: all cores)
#   tools/selfcheck.sh --quick    first toolchain only: build, smoke test, host
#                                 test, vector tables and TrustZone code. Skips
#                                 clock variants, refused settings, DMA and USB
#                                 programs, libraries, docs, fuzzing, clangd.
#                                 For the edit loop: it never prints ALL CHECKS
#                                 PASSED, so it does not replace a full run.
#   tools/selfcheck.sh --board nucleo_f030r8 [--board ...]   only these boards
#                                 (alone it implies --quick; QUICK=1 also works)
#
# 1. every board (and TZ variants) builds with no warnings
# 2. vector tables: console IRQ slot -> its handler, Reset, SysTick, stack
# 3. TrustZone: SG veneers in NSC, BXNS returns, BLXNS world switch
# 4. drivers: tests/host/ run on the PC
# 5. clangd --check: zero diagnostics on every .c/.h (skipped without clangd)
set -eu
cd "$(dirname "$0")/.."

quick=${QUICK:-}
sel=
while [ $# -gt 0 ]; do
    case $1 in
        --quick) quick=1 ;;
        --board) [ -n "${2:-}" ] && [ -d "boards/$2" ] || { echo "selfcheck: unknown board '${2:-}' (see: ls boards)" >&2; exit 2; }
                 sel="$sel $2"; quick=1; shift ;;
        -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
        *) break ;; # --job, run by this script itself
    esac
    shift
done

# GNU make 4+ (the Makefile uses $(file)): macOS ships 3.81, Homebrew installs gmake
MK=$(command -v gmake || echo make)

# Homebrew's llvm is keg-only: its tools are not on PATH (Apple's clang is, but it
# has no llvm-objcopy, llvm-nm, ld.lld...).
if [ "$(uname -s)" = Darwin ] && ! command -v llvm-objcopy >/dev/null 2>&1; then
    for p in /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin; do
        if [ -d "$p" ]; then PATH="$p:$PATH"; break; fi
    done
fi

fail=0
bad() { echo "  FAIL $*"; fail=1; }

if [ -z "${TOOLCHAINS:-}" ]; then
    TOOLCHAINS=""
    command -v "${ARM_GCC_PREFIX:-arm-none-eabi-}gcc" >/dev/null 2>&1 && TOOLCHAINS="gcc"
    have_llvm=1
    for t in clang ld.lld llvm-objcopy llvm-nm llvm-objdump llvm-size; do
        command -v $t >/dev/null 2>&1 || have_llvm=
    done
    [ -z "$have_llvm" ] || TOOLCHAINS="$TOOLCHAINS clang"
fi
[ -n "$TOOLCHAINS" ] || { echo "no toolchain found"; exit 1; }
if [ -n "$quick" ]; then TOOLCHAINS=${TOOLCHAINS# }; TOOLCHAINS=${TOOLCHAINS%% *}; fi

boards=$(echo ${sel:-$(ls boards)})  # one line, single spaces: add() matches " $boards "

tc=${TOOLCHAINS##* }
case $tc in clang) NM=llvm-nm; OBJDUMP=llvm-objdump; OBJCOPY=llvm-objcopy ;;
            *) NM=${ARM_GCC_PREFIX:-arm-none-eabi-}nm; OBJDUMP=${ARM_GCC_PREFIX:-arm-none-eabi-}objdump; OBJCOPY=${ARM_GCC_PREFIX:-arm-none-eabi-}objcopy ;; esac

# --- jobs -------------------------------------------------------------------
# The builds and host tests are independent, so each is a job_* function, run
# $JOBS at a time. A job has a directory of its own, $dir, and builds only there
# (build_check, whose output the later checks read, has one per toolchain and
# board). Its output is printed in one piece when it finishes.

has_tz() { $MK -s BOARD="$1" TZ=1 info >/dev/null 2>&1; }

job_build() { # toolchain board
    for tz in 0 1; do
        if [ "$tz" = 1 ] && ! has_tz "$2"; then continue; fi
        log=$($MK -s -B BOARD="$2" TOOLCHAIN="$1" TZ="$tz" BUILD_DIR="build/selfcheck-$1" 2>&1) || { bad "$1 $2 TZ=$tz"; echo "$log" | grep -m5 -i error || true; continue; }
        if echo "$log" | grep -q "warning:"; then bad "$1 $2 TZ=$tz has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   build: $1 $2 TZ=$tz"; fi
    done
}

# Every driver API on every board: macros nobody expands are never compiled.
job_smoke() { # toolchain board
    for tz in 0 1; do
        if [ "$tz" = 1 ] && ! has_tz "$2"; then continue; fi
        log=$($MK -s -B BOARD="$2" TOOLCHAIN="$1" TZ="$tz" APP_SRCS=tests/hal_smoke.c EXTRA_CFLAGS=-DFW_DMA_IGNORE_USES BUILD_DIR="$dir/build" 2>&1) || { bad "$1 $2 TZ=$tz smoke"; echo "$log" | grep -m5 -i error || true; continue; }
        if echo "$log" | grep -q "warning:"; then bad "$1 $2 TZ=$tz smoke has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   smoke: $1 $2 TZ=$tz"; fi
        # The timer driver's weak handler must have beaten the weak alias in
        # vectors.c (it depends on link order).
        elf="$dir/build/$2/app.elf"
        [ "$tz" = 1 ] && elf="$dir/build/$2/nonsecure.elf"
        case $1 in clang) nm=llvm-nm ;; *) nm=${ARM_GCC_PREFIX:-arm-none-eabi-}nm ;; esac
        $nm "$elf" | awk '$3 == "Default_Handler" { d = $1 }
                          $3 ~ /^TIM1_([A-Z0-9_]*_)?UP[A-Z0-9_]*_IRQHandler$/ { t = $1 }
                          END { exit !(t != "" && t != d) }' || bad "$1 $2 TZ=$tz: TIM1 vector is not the driver's handler"
    done
}

# Driver logic, run on the PC against each board's device header.
job_host() { # board
    log=$($MK -s BOARD="$1" BUILD_DIR="$dir/build" host-test 2>&1) || { bad "host test $1"; echo "$log" | grep -m12 -E 'error|failed|sim:|ld:|undefined|Undefined' || true; return; }
    if echo "$log" | grep -q "warning:"; then bad "host test $1 has warnings"; echo "$log" | grep -m5 warning: || true; else echo "  ok   host test: $1"; fi
}

# A clock tree other than the board's default: the drivers' compile-time
# arithmetic and clock_init() itself.
job_clock() { # "board flags"
    b=${1%% *} flags=${1#* }
    log=$($MK -s -B BOARD="$b" APP_SRCS=tests/hal_smoke.c BUILD_DIR="$dir/build" EXTRA_CFLAGS="$flags -DFW_DMA_IGNORE_USES" all 2>&1 &&
          $MK -s BOARD="$b" BUILD_DIR="$dir/build" EXTRA_CFLAGS="$flags" host-test 2>&1) ||
        { bad "clock $1"; echo "$log" | grep -m12 -E 'error|failed|sim:|ld:|undefined|Undefined' || true; return; }
    if echo "$log" | grep -q "warning:"; then bad "clock $1 has warnings"; else echo "  ok   clock: $1"; fi
}

# A setting that must be refused, and with the reason.
job_refused() { # "board flags|expected message"
    cfg=${1%|*} msg=${1#*|}
    b=${cfg%% *} flags=${cfg#* }
    app=
    case $flags in *SMOKE_*) app="APP_SRCS=tests/hal_smoke.c" flags="$flags -DFW_DMA_IGNORE_USES" ;; esac
    if log=$($MK -s -B BOARD="$b" BUILD_DIR="$dir/build" $app EXTRA_CFLAGS="$flags" all 2>&1); then
        bad "$cfg was accepted"
    elif echo "$log" | grep -q "$msg"; then
        echo "  ok   refused: $cfg"
    else
        bad "$cfg refused without '$msg'"
    fi
}

# TrustZone: an interrupt the non-secure image does not own is a build error.
tz_irq() { # toolchain board case flags expected-message ("" = must build)
    log=$($MK -s -B BOARD="$2" TOOLCHAIN="$1" TZ=1 APP_SRCS=tests/tz_irq.c EXTRA_CFLAGS="-DCASE=$3 -DFW_DMA_IGNORE_USES $4" BUILD_DIR="$dir/build" all 2>&1) && built=1 || built=0
    if [ -z "$5" ]; then
        if [ "$built" = 1 ] && ! echo "$log" | grep -q "warning:"; then echo "  ok   $1 $2 TZ interrupt case $3 builds"
        else bad "$1 $2 TZ interrupt case $3"; echo "$log" | grep -m5 -E 'error|warning:' || true; fi
    elif [ "$built" = 0 ] && echo "$log" | grep -q "$5"; then echo "  ok   $1 $2 TZ interrupt case $3 unlisted: refused"
    else bad "$1 $2 TZ interrupt case $3 not refused"; fi
}
# TrustZone: a peripheral listed in CFG_TZ_S_PERIPHS cannot be initialised by the
# non-secure image (tests/tz_periph.c), and the secure image sets its TZSC bit.
tz_periph() { # toolchain board case stem expected-message ("" = must build)
    log=$($MK -s -B BOARD="$2" TOOLCHAIN="$1" TZ=1 APP_SRCS=tests/tz_periph.c EXTRA_CFLAGS="-DCASE=$3 -DTZP_STEM=$4 -include tests/tz_periph_list.h -include tests/tz_irq_list.h -DFW_DMA_IGNORE_USES" BUILD_DIR="$dir/build" all 2>&1) && built=1 || built=0
    if [ -z "$5" ]; then
        if [ "$built" = 1 ] && ! echo "$log" | grep -q "warning:"; then echo "  ok   $1 $2 TZ peripheral case $3 ($4 listed) builds"
        else bad "$1 $2 TZ peripheral case $3 ($4 listed)"; echo "$log" | grep -m5 -E 'error|warning:' || true; fi
    elif [ "$built" = 0 ] && echo "$log" | grep -q "$5"; then echo "  ok   $1 $2 TZ peripheral case $3 listed: refused"
    else bad "$1 $2 TZ peripheral case $3 not refused"; fi
}
job_tz() { # toolchain board
    for c in 1 2 3 4 6 7 8; do
        tz_irq "$1" "$2" "$c" "" "this interrupt is secure"
        tz_irq "$1" "$2" "$c" "-include tests/tz_irq_list.h" ""
    done
    tz_irq "$1" "$2" 5 "" ""
    tz_irq "$1" "$2" 1 -DSOURCE_LIST "define CFG_TZ_NS_IRQS in app/config.h"
    for c in "1 UART_USART1" "2 SPI_SPI1" "3 I2C_I2C1" "4 TIM_TIM3" "5 ADC_ADC1" "6 DAC_DAC1"; do
        set -- "$1" "$2" $c
        tz_periph "$1" "$2" "$3" "$4" "this peripheral is secure"
        tz_periph "$1" "$2" "$3" PERIPH_RNG ""
    done
    # The secure image really hands the listed lines over: it differs.
    d=$dir/build/$2
    for l in "" "-include tests/tz_irq_list.h"; do
        $MK -s -B BOARD="$2" TOOLCHAIN="$1" TZ=1 EXTRA_CFLAGS="$l -DFW_DMA_IGNORE_USES" BUILD_DIR="$dir/build" "$d/secure.elf" "$d/secure_phys.hex" >/dev/null 2>&1 || bad "$1 $2: secure image with list '$l'"
        cp "$d/secure_phys.hex" "$dir/${l:+listed}plain.hex" 2>/dev/null || true
    done
    if cmp -s "$dir/plain.hex" "$dir/listedplain.hex"; then bad "$1 $2: secure image ignores CFG_TZ_NS_IRQS"
    else echo "  ok   $1 $2: secure image hands the listed interrupts over"; fi
    # ... and makes the listed peripherals secure.
    $MK -s -B BOARD="$2" TOOLCHAIN="$1" TZ=1 EXTRA_CFLAGS="-DTZP_STEM=UART_USART2 -include tests/tz_periph_list.h -DFW_DMA_IGNORE_USES" BUILD_DIR="$dir/build" "$d/secure.elf" "$d/secure_phys.hex" >/dev/null 2>&1 || bad "$1 $2: secure image with CFG_TZ_S_PERIPHS"
    if cmp -s "$dir/plain.hex" "$d/secure_phys.hex"; then bad "$1 $2: secure image ignores CFG_TZ_S_PERIPHS"
    else echo "  ok   $1 $2: secure image makes the listed peripherals secure"; fi
}

# The USB echo program and the hash and AES known-answer programs must build.
job_program() { # name toolchain board tz [flags]
    log=$($MK -s -B BOARD="$3" TOOLCHAIN="$2" TZ="$4" APP_SRCS="tests/$1.c" EXTRA_CFLAGS="${5:-}" BUILD_DIR="$dir/build" 2>&1) || { bad "$2 $3 TZ=$4 $1"; echo "$log" | grep -m5 -i error || true; return; }
    if echo "$log" | grep -q "warning:"; then bad "$2 $3 TZ=$4 $1 has warnings"; else echo "  ok   $1: $2 $3 TZ=$4"; fi
}

# CFG_DMA_USES: lists that must build, and mistakes that must be named.
job_dma() { # board case [expected-message; none = must build]
    log=$($MK -s -B BOARD="$1" APP_SRCS=tests/dma_uses.c EXTRA_CFLAGS="-DCASE=$2" BUILD_DIR="$dir/build" all 2>&1) && built=1 || built=0
    if [ -z "${3:-}" ]; then
        if [ "$built" = 1 ] && ! echo "$log" | grep -q "warning:"; then echo "  ok   $1 DMA case $2 builds"
        else bad "$1 DMA case $2"; echo "$log" | grep -m5 -E 'error|warning:' || true; fi
    elif [ "$built" = 0 ] && echo "$log" | grep -q "$3"; then echo "  ok   $1 DMA case $2 refused: $3"
    else bad "$1 DMA case $2 not refused with: $3"; fi
}

if [ "${1:-}" = --job ]; then # internal: run the job queued in directory $2
    dir=$2
    set -f
    old_ifs=$IFS
    IFS='
'
    set -- $(cat "$dir/args")
    IFS=$old_ifs
    set +f
    status=0
    ( "$@"; exit "$fail" ) >"$dir/out" 2>&1 || status=$?
    [ "$status" = 0 ] || grep -q "FAIL" "$dir/out" || echo "  FAIL $* (exited with $status)" >>"$dir/out"
    echo "$status" >"$dir/status"
    n=$(ls "$(dirname "$dir")"/*/status 2>/dev/null | wc -l)
    echo "  [$n/$(ls -d "$(dirname "$dir")"/* | wc -l)]"
    cat "$dir/out"
    exit 0
fi

JOBS=${JOBS:-$(nproc 2>/dev/null || echo 4)}
export TOOLCHAINS
work=build/selfcheck-jobs
rm -rf "$work"
njobs=0
# --quick keeps only the jobs that cover the code in the edit loop, for the
# selected boards. The queue below is the same list as for a full run.
add() {
    if [ -n "$quick" ]; then
        case $1 in
            job_host) b=$2 ;;
            job_build|job_smoke) b=$3 ;;
            *) return 0 ;;
        esac
        case " $boards " in *" $b "*) ;; *) return 0 ;; esac
    fi
    njobs=$((njobs + 1))
    mkdir -p "$work/$((1000 + njobs))"
    printf '%s\n' "$@" >"$work/$((1000 + njobs))/args"
}

# The slowest first, so that none of them is left running alone at the end.
for b in $boards; do add job_host "$b"; done
hse="-DCFG_CLK_SRC=CLK_SRC_HSE"
for cfg in "nucleo_l552ze_q -DCFG_SYSCLK_HZ=8000000u" \
           "nucleo_g564re -DCFG_SYSCLK_HZ=32000000u" \
           "nucleo_l552ze_q -DCFG_SYSCLK_HZ=16000000u" \
           "nucleo_l552ze_q -DCFG_SYSCLK_HZ=24000000u" \
           "nucleo_l552ze_q -DCFG_SYSCLK_HZ=110000000u" \
           "nucleo_g564re $hse -DCFG_SYSCLK_HZ=160000000u" \
           "nucleo_g564re $hse -DCFG_SYSCLK_HZ=280000000u" \
           "nucleo_f401re $hse"; do
    add job_clock "$cfg"
done
for t in $TOOLCHAINS; do
    for b in $boards; do
        if has_tz "$b"; then add job_tz "$t" "$b"; fi
        add job_build "$t" "$b"
        add job_smoke "$t" "$b"
    done
    for u in "nucleo_l552ze_q 1" "nucleo_l552ze_q 0" "nucleo_g564re 1" "nucleo_g564re 0"; do
        add job_program usb_echo "$t" ${u}
        add job_program usb_composite "$t" ${u}
        add job_program hash_kat "$t" ${u}
        add job_program aes_kat "$t" ${u}
    done
    add job_program usb_echo "$t" nucleo_f401re 0 "$hse"
    add job_program usb_composite "$t" nucleo_f401re 0 "$hse"
done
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
            "nucleo_l552ze_q -DSMOKE_AES|this chip has no AES unit" \
            "nucleo_f030r8 -DSMOKE_I2S_NONE|has no I2S mode" \
            "nucleo_l552ze_q -DSMOKE_I2S_NONE|has no I2S mode" \
            "nucleo_f401re -DSMOKE_I2S_RATE=1000u|I2S rate not reachable" \
            "nucleo_g071rb -DSMOKE_I2S_RATE=1000u|I2S rate not reachable" \
            "nucleo_g564re -DSMOKE_I2S_RATE=1000u|I2S rate not reachable" \
            "nucleo_f401re -DSMOKE_BAUD=1200u|baud rate not reachable" \
            "nucleo_f030r8 -DCFG_CONSOLE_BAUD=600u|console baud rate not reachable" \
            "nucleo_l552ze_q -DCFG_CONSOLE_BAUD=30000000u|console baud rate not reachable"; do
    add job_refused "$case"
done
for b in $boards; do add job_dma "$b" 1 "UART_USART1_RX is not in CFG_DMA_USES"; done
add job_dma nucleo_f030r8 2 "DMA clash: SPI_SPI1_RX"
add job_dma nucleo_f401re 3 "DMA clash: UART_USART6_TX"
add job_dma nucleo_g071rb 2
add job_dma nucleo_l552ze_q 2
add job_dma nucleo_g564re 2
add job_dma nucleo_g071rb 5
add job_dma nucleo_l552ze_q 5
add job_dma nucleo_g564re 5
add job_dma nucleo_f030r8 5 "DAC_DAC1_CH1"
for b in $boards; do add job_dma "$b" 6; done
add job_dma nucleo_f030r8 7 "DMA clash: I2C_I2C1_TX"
add job_dma nucleo_g071rb 4 "more transfers than the chip has DMA channels"

echo "== builds and host tests (${TOOLCHAINS# }; $njobs jobs, $JOBS at a time)"
ls -d "$work"/* | xargs -P "$JOBS" -I{} sh tools/selfcheck.sh --job {} || bad "the job runner"
for d in "$work"/*; do
    # A job that was killed leaves no status: that is a failure too.
    s=$(cat "$d/status" 2>/dev/null || echo missing)
    [ "$s" = 0 ] || fail=1
    [ "$s" != missing ] || bad "$(tr '\n' ' ' <"$d/args") did not finish"
done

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

if [ -n "$quick" ]; then
    rm -rf build/selfcheck-*
    if [ "$fail" = 0 ]; then echo "QUICK CHECKS PASSED ($TOOLCHAINS; $(echo $boards | wc -w) board(s)); run tools/selfcheck.sh without --quick before you finish"
    else echo "SOME CHECKS FAILED"; exit 1; fi
    exit 0
fi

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
    $MK -s -B LIBS_FILE=$t/fw.libs LIBS_DIR=$t/libs BUILD_DIR=$t/out \
        APP_SRCS=$t/demo/example/main.c &&
    [ -f $t/libs/leaf/src/leaf.c ] && [ ! -e $t/libs/demo/example ] && [ -d $t/libs/demo/include ] &&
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
if [ -d $t/libs/leaf ]; then echo nucleo_l552ze_q >$t/libs/leaf/fw.boards; else bad "fw.boards: the libraries step above left no libs/leaf"; fi
board_build() {
    $MK -s -B BOARD="$1" LIBS_FILE=$t/fw.libs LIBS_DIR=$t/libs BUILD_DIR=$t/out \
        APP_SRCS=$t/demo/example/main.c 2>&1
}
if log=$(board_build nucleo_f030r8); then bad "fw.boards: a wrong board was accepted"
elif echo "$log" | grep -q "library 'leaf' needs board nucleo_l552ze_q"; then echo "  ok   wrong board refused"
else bad "fw.boards: refused without the reason"; echo "$log" | tail -5; fi
board_build nucleo_l552ze_q >/dev/null && echo "  ok   listed board builds" || bad "fw.boards: listed board does not build"
# fw.worlds (TrustZone): a library that lists 'secure' and is asked for it goes
# into the secure image too, one that does not list it is refused there, and a
# secure-only one is refused without TrustZone.
printf 'nonsecure\nsecure\n' >$t/libs/leaf/fw.worlds
echo "leaf $PWD/$t/leaf world=both" >$t/fw.libs.worlds
world_build() {
    $MK -s -B BOARD=nucleo_l552ze_q TZ="$1" LIBS_FILE=$t/fw.libs.worlds LIBS_DIR=$t/libs BUILD_DIR=$t/out-worlds 2>&1
}
rm -rf $t/out-worlds
if log=$(world_build 1) && ! echo "$log" | grep -q "warning:" &&
   [ -n "$(find $t/out-worlds -path '*/secure/*' -name leaf.o)" ] &&
   [ -n "$(find $t/out-worlds -path '*/nonsecure/*' -name leaf.o)" ]; then
    echo "  ok   world=both: the library is built into both images"
else bad "fw.worlds: world=both did not build into both images"; echo "$log" | tail -5; fi
printf 'nonsecure\n' >$t/libs/leaf/fw.worlds
if log=$(world_build 1); then bad "fw.worlds: an unlisted world was accepted"
elif echo "$log" | grep -q "fw.worlds lists only: nonsecure"; then echo "  ok   unlisted world refused"
else bad "fw.worlds: refused without the reason"; echo "$log" | tail -5; fi
printf 'secure\n' >$t/libs/leaf/fw.worlds
echo "leaf $PWD/$t/leaf" >$t/fw.libs.worlds
if log=$(world_build 0); then bad "fw.worlds: a secure-only library built without TrustZone"
elif echo "$log" | grep -q "only runs in the secure world"; then echo "  ok   secure-only library refused without TZ"
else bad "fw.worlds: refused without the reason"; echo "$log" | tail -5; fi
rm -rf $t/out-worlds
world_build 1 >/dev/null && [ -z "$(find $t/out-worlds -path '*/nonsecure/*' -name leaf.o)" ] &&
    [ -n "$(find $t/out-worlds -path '*/secure/*' -name leaf.o)" ] &&
    echo "  ok   secure-only library goes to the secure image alone" ||
    bad "fw.worlds: a secure-only library was not built into the secure image alone"
rm -rf build/libcheck/demo

python3 -I -m unittest discover -s tests/libs >build/selfcheck-libtests.log 2>&1 &&
    echo "  ok   tests/libs (library manager)" || { bad "tests/libs"; tail -15 build/selfcheck-libtests.log; }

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
# Mach-O's ld refuses the driver's undefined weak LLVMFuzzerInitialize otherwise.
weak_ld=; [ "$(uname -s)" != Darwin ] || weak_ld=-Wl,-undefined,dynamic_lookup
if gcc build/selfcheck-bug.c core/fuzz/standalone.c $weak_ld -o build/selfcheck-bug 2>/dev/null &&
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
    ./fw compdb --all >/dev/null
    out=build/selfcheck-clangd
    rm -rf "$out"
    mkdir -p "$out"
    files=$(find app core chip drivers include boards tests -name '*.[ch]' | sort)
    printf '%s\n' "$files" | CLANGD="$CLANGD" OUT_DIR="$out" xargs -P "$JOBS" -I{} sh -c '
        name=$OUT_DIR/$(printf %s "$1" | tr / _)
        "$CLANGD" --check="$1" --compile-commands-dir=. >"$name.log" 2>&1
        grep -E "^E\[[^]]*\] \[[A-Za-z_-]+\] Line" "$name.log" >"$name.diag"
        : >"$name.done"' _ {} || bad "the clangd runner"
    n=0; total=0
    for f in $files; do
        total=$((total + 1))
        name=$out/$(printf %s "$f" | tr / _)
        if [ ! -f "$name.done" ]; then n=$((n + 1)); bad "$f: not checked"
        elif [ -s "$name.diag" ]; then n=$((n + 1)); bad "$f"; head -3 "$name.diag"; fi
    done
    [ "$n" = 0 ] && echo "  ok   $total files, 0 diagnostics"
else
    echo "== clangd: not installed, skipped"
fi

rm -rf build/selfcheck-*
[ "$fail" = 0 ] && echo "ALL CHECKS PASSED" || { echo "SOME CHECKS FAILED"; exit 1; }
