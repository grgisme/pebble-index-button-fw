#!/usr/bin/env python3
"""Hung-state CPU check on real Cortex-M0+ code (hangm0/hang_m0.c, built with the firmware's CPU flags) under Unicorn.
For each wedge: the code really never reloads the watchdog register for the whole watchdog period (2048 ms at 16 MHz,
cycles estimated with the ARMv6-M table used in m0_run.py), never returns, and with 'cpsid i' PRIMASK stays 1 the whole time.
A healthy main loop is the control: it reloads often enough that the watchdog never expires.
Unicorn does not model the watchdog or the NMI: those are the host model in hang.c (NMI is not maskable on ARMv6-M, so
masked interrupts change nothing). Needs: python3 with unicorn + capstone, arm-none-eabi-gcc."""
import os, subprocess, sys
from unicorn import *
from unicorn.arm_const import *
import capstone as cs

os.chdir(os.path.dirname(os.path.abspath(__file__)))
subprocess.check_call(["hangm0/build.sh"])
BASE = 0x07FC0000; WDG = 0x50003100; HZ = 16_000_000
WDG_MS = 200 * 10.24
img = open("hangm0/hang_m0.bin", "rb").read()
syms = {}
for line in subprocess.check_output(["arm-none-eabi-nm", "hangm0/hang_m0.elf"], text=True).split("\n"):
    p = line.split()
    if len(p) == 3: syms[p[2]] = int(p[0], 16)
md = cs.Cs(cs.CS_ARCH_ARM, cs.CS_MODE_THUMB | cs.CS_MODE_MCLASS)
SENT = BASE + 0x3F00

def cost(ins):
    m = ins.mnemonic
    if m.startswith(("ldm", "stm", "push", "pop")):
        n = len(ins.op_str.split("{")[-1].split(","))
        return 1 + n + (2 if "pc" in ins.op_str else 0)
    if m.startswith(("ldr", "str")): return 2
    if m == "bl": return 4
    if m in ("bx", "blx"): return 3
    if m.startswith("b"): return 2
    return 1

def new_uc():
    mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    mu.mem_map(BASE, 0x10000); mu.mem_write(BASE, img)
    mu.mem_map(0x50000000, 0x4000)                 # peripheral space: reads 0 forever, writes accepted
    mu.mem_map(0x07FD0000, 0x4000)                 # stack
    return mu

fails = 0
def check(c, msg):
    global fails
    print(("ok:   " if c else "FAIL: ") + msg); fails += (not c)

def start(mu, name):
    mu.reg_write(UC_ARM_REG_SP, 0x07FD0000 + 0x3F00); mu.reg_write(UC_ARM_REG_LR, SENT | 1)
    return syms[name] | 1

def healthy():
    mu = new_uc(); cyc = [0]; t_wr = []
    def code(uc, a, s, ud): cyc[0] += cost(next(md.disasm(bytes(uc.mem_read(a, s)), a)))
    def wr(uc, acc, a, s, v, ud): t_wr.append(cyc[0])
    mu.hook_add(UC_HOOK_CODE, code, begin=BASE, end=BASE + len(img))
    mu.hook_add(UC_HOOK_MEM_WRITE, wr, begin=WDG, end=WDG + 1)
    mu.emu_start(start(mu, "h_healthy"), SENT)
    gaps = [(b - a) / HZ * 1000 for a, b in zip(t_wr, t_wr[1:])]
    check(len(t_wr) == 20, f"healthy loop reloads the watchdog {len(t_wr)} times and returns")
    check(max(gaps) < WDG_MS / 100, f"longest gap between reloads {max(gaps):.2f} ms, far below the {WDG_MS:.0f} ms period")

def wedge(name, masked, desc):
    mu = new_uc(); writes = [0]
    mu.hook_add(UC_HOOK_MEM_WRITE, lambda uc, acc, a, s, v, ud: writes.__setitem__(0, writes[0] + 1), begin=WDG, end=WDG + 1)
    # measure cycles per instruction of this loop with a short hooked run, then run native
    cyc = [0]; ins = [0]
    def code(uc, a, s, ud): cyc[0] += cost(next(md.disasm(bytes(uc.mem_read(a, s)), a))); ins[0] += 1
    h = mu.hook_add(UC_HOOK_CODE, code, begin=BASE, end=BASE + len(img))
    pc = start(mu, name)
    mu.emu_start(pc, SENT, count=3000)
    c0, i0 = cyc[0], ins[0]
    mu.hook_del(h)
    pc = mu.reg_read(UC_ARM_REG_PC) | 1
    tail_cpi = None
    # cycles per instruction in steady state: hooked 2000 more instructions
    cyc[0] = ins[0] = 0
    h = mu.hook_add(UC_HOOK_CODE, code, begin=BASE, end=BASE + len(img))
    mu.emu_start(pc, SENT, count=2000); cpi = cyc[0] / ins[0]
    mu.hook_del(h)
    need = int(WDG_MS / 1000 * HZ / cpi)            # instructions that fit in one watchdog period
    done = 0; returned = False
    while done < need:
        pc = mu.reg_read(UC_ARM_REG_PC) | 1
        step = min(2_000_000, need - done)
        mu.emu_start(pc, SENT, count=step); done += step
        if (mu.reg_read(UC_ARM_REG_PC) & ~1) == SENT & ~1: returned = True; break
    pc = mu.reg_read(UC_ARM_REG_PC) & ~1
    f_lo = syms[name]; f_hi = f_lo + 0x20
    elapsed = (done * cpi + c0) / HZ * 1000
    primask = mu.reg_read(UC_ARM_REG_PRIMASK) & 1
    check(not returned and f_lo <= pc < f_hi, f"{desc}: still inside {name} after {elapsed:.0f} ms of CPU time (pc=0x{pc:08x})")
    check(writes[0] == 1, f"{desc}: watchdog reloaded {writes[0]} time (the initial one) in {elapsed:.0f} ms, so it expires")
    check(primask == (1 if masked else 0), f"{desc}: PRIMASK={primask} ({'interrupts masked, no IRQ can run' if masked else 'IRQs enabled but none arrives'})")
    return elapsed

print("[M0-A] control: a main loop that reloads")
healthy()
print("\n[M0-B] wedges (2048 ms nominal watchdog period at 16 MHz)")
wedge("h_loop", False, "main loop wedged")
wedge("h_masked", True, "interrupts masked")
wedge("h_burst", False, "stuck polling a burst/radio flag")
wedge("h_blewake", True, "waiting for a BLE wake with its IRQ masked")
print("\nRESULT:", "PASS" if not fails else "FAIL"); sys.exit(1 if fails else 0)
