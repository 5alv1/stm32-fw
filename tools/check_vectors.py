#!/usr/bin/env python3
"""check_vectors.py <board> <app.elf> <nm> <objcopy>

Checks the linked vector table against the CMSIS header: slot 16+IRQn of the
board's console points at <INST>_IRQHandler, slot 1 at Reset_Handler, slot 15
at SysTick_Handler, slot 0 at the top of RAM."""
import glob
import os
import re
import subprocess
import sys
import tempfile


def main():
    board, elf, nm, objcopy = sys.argv[1:5]
    con = re.search(r"BOARD_CONSOLE UART_(\w+)", open(f"boards/{board}/board.h").read()).group(1)
    mk = open(f"boards/{board}/board.mk").read()
    dev = re.search(r"DEVICE_HEADER\s*:=\s*(\S+)", mk).group(1)
    hdr = glob.glob(f"vendor/*/Include/{dev}")[0]
    irq = int(re.search(rf"\b{con}_IRQn\s*=\s*(\d+)", open(hdr).read()).group(1))

    out = subprocess.run([nm, elf], capture_output=True, text=True, check=True).stdout
    syms = {p[2]: int(p[0], 16) for p in (l.split() for l in out.splitlines()) if len(p) == 3}
    fd, tmp = tempfile.mkstemp()
    os.close(fd)
    subprocess.run([objcopy, "-O", "binary", "--only-section=.isr_vector", elf, tmp], check=True)
    data = open(tmp, "rb").read()
    os.remove(tmp)

    def slot(i):
        return int.from_bytes(data[i * 4:i * 4 + 4], "little")

    problems = []
    if slot(16 + irq) != syms[f"{con}_IRQHandler"] | 1:
        problems.append(f"{con}_IRQn slot does not point at {con}_IRQHandler")
    if slot(1) != syms["Reset_Handler"] | 1:
        problems.append("Reset vector wrong")
    if slot(15) != syms["SysTick_Handler"] | 1:
        problems.append("SysTick vector wrong")
    if slot(0) != syms["_estack"]:
        problems.append("initial SP is not _estack")
    if problems:
        print(f"  FAIL {board}: " + "; ".join(problems))
        sys.exit(1)
    print(f"  ok   {board}: {len(data) // 4} vectors, {con}_IRQn={irq}, SP=0x{slot(0):08x}")


if __name__ == "__main__":
    main()
