#!/usr/bin/env python3
"""Run the SDK-built button_core object (linked via m0/build.sh) under the Unicorn Cortex-M0+ emulator.
Checks (a) the code runs on M0+ and produces the same advert bytes as an independent Python
SipHash, (b) CPU cost of each entry point in estimated M0+ cycles (-> CPU awake time at 16 MHz).
Cycle model: per-instruction table for ARMv6-M (Cortex-M0+ TRM): ALU 1, LDR/STR 2, LDM/STM 1+N,
taken branch 2 (BL 4, BX/BLX 3), MUL 1. Flash wait states are ignored because the ring runs from RAM."""
import struct, subprocess, sys
from unicorn import *
from unicorn.arm_const import *
import capstone as cs

BASE = 0x07FC0000
import os; os.chdir(os.path.dirname(os.path.abspath(__file__)))
img = open("m0/m0.bin", "rb").read()
syms = {}
for line in subprocess.check_output(["arm-none-eabi-nm", "m0/m0.elf"], text=True).split("\n"):
    p = line.split()
    if len(p) == 3: syms[p[2]] = int(p[0], 16)

def rotl(x, b): return ((x << b) | (x >> (64 - b))) & (2**64 - 1)
def siphash24(key, data):
    M = 2**64 - 1
    k0, k1 = struct.unpack("<QQ", key)
    v = [k0 ^ 0x736f6d6570736575, k1 ^ 0x646f72616e646f6d, k0 ^ 0x6c7967656e657261, k1 ^ 0x7465646279746573]
    def rnd():
        v0, v1, v2, v3 = v
        v0 = (v0 + v1) & M; v1 = rotl(v1, 13) ^ v0; v0 = rotl(v0, 32)
        v2 = (v2 + v3) & M; v3 = rotl(v3, 16) ^ v2
        v0 = (v0 + v3) & M; v3 = rotl(v3, 21) ^ v0
        v2 = (v2 + v1) & M; v1 = rotl(v1, 17) ^ v2; v2 = rotl(v2, 32)
        v[:] = [v0, v1, v2, v3]
    n = len(data) & ~7
    for i in range(0, n, 8):
        m = struct.unpack("<Q", data[i:i+8])[0]; v[3] ^= m; rnd(); rnd(); v[0] ^= m
    b = (len(data) << 56) | int.from_bytes(data[n:], "little")
    v[3] ^= b; rnd(); rnd(); v[0] ^= b; v[2] ^= 0xff
    for _ in range(4): rnd()
    return v[0] ^ v[1] ^ v[2] ^ v[3]

mu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
mu.mem_map(BASE, 0x10000)
mu.mem_write(BASE, img)
md = cs.Cs(cs.CS_ARCH_ARM, cs.CS_MODE_THUMB | cs.CS_MODE_MCLASS)
SENT = BASE + 0xF000
cycles = 0; insns = 0
def cost(ins):
    m = ins.mnemonic
    if m.startswith(("ldm", "stm", "push", "pop")):
        n = len(ins.op_str.split("{")[-1].split(","))
        return 1 + n + (2 if "pc" in ins.op_str else 0)
    if m.startswith(("ldr", "str")): return 2
    if m == "bl": return 4
    if m in ("bx", "blx"): return 3
    if m.startswith("b"): return 2   # worst case: taken
    return 1
def hook(uc, addr, size, ud):
    global cycles, insns
    ins = next(md.disasm(bytes(uc.mem_read(addr, size)), addr))
    cycles += cost(ins); insns += 1
mu.hook_add(UC_HOOK_CODE, hook, begin=BASE, end=BASE + len(img))

def call(name, *args):
    global cycles, insns
    cycles = insns = 0
    for i, a in enumerate(args): mu.reg_write(UC_ARM_REG_R0 + i, a)
    mu.reg_write(UC_ARM_REG_SP, BASE + 0xE000)
    mu.reg_write(UC_ARM_REG_LR, SENT | 1)
    mu.emu_start(syms[name] | 1, SENT)
    return cycles, insns

KEY = bytes(range(16)); KEYADDR = BASE + 0xE800
mu.mem_write(KEYADDR, KEY)
NAMES = {1:"burst_start",2:"recovery_start",3:"adv_update",4:"adv_stop",5:"timer_arm",6:"timer_cancel",7:"failsafe",8:"disconnect",9:"bootlog_clear",10:"idle"}
def log():
    base = syms["g_log"]; n = struct.unpack("<I", mu.mem_read(syms["g_nlog"], 4))[0]
    out = []
    for i in range(min(n, 64)):
        k, a, b = struct.unpack("<III", mu.mem_read(base + 28*i, 12)); ad = bytes(mu.mem_read(base + 28*i + 12, 16))
        out.append((NAMES[k], a, b, ad))
    return out
def kinds(): return [k for k, *_ in log()]
fails = 0
def check(cond, msg):
    global fails
    print(("ok:   " if cond else "FAIL: ") + msg); fails += (not cond)
def tag_ok(ad):
    flags = ad[4]
    exp = siphash24(KEY, bytes([ad[7], ad[5], ad[6], flags])) & 0xFFFFFFFF
    return struct.unpack("<I", ad[8:12])[0] == exp
def adv_entries(): return [(k, a, b, ad) for k, a, b, ad in log() if k in ("burst_start", "recovery_start", "adv_update")]

print("code size (text+data):", len(img), "bytes (button_core + HAL stubs); object sha256:", open("m0/obj.sha256").read().split()[0][:16])

print("\n[A] boot: window timer armed, recovery advert after stack ready")
c, i = call("t_init", KEYADDR, 0xA7); print(f"  bc_init            {i:5d} insns ~{c:5d} cycles = {c/16:7.1f} us")
check(("timer_arm", 1, 30000) in [(k, a, b) for k, a, b, _ in log()], "bc_init arms the 30 s window timer (id 1)")
check("recovery_start" not in kinds(), "no advert before the stack is ready")
c, i = call("t_ready"); print(f"  bc_on_stack_ready  {i:5d} insns ~{c:5d} cycles = {c/16:7.1f} us")
A = adv_entries(); check(len(A) == 1 and A[0][0] == "recovery_start", "recovery advert started")
check(A[0][3][0] == 11 and A[0][3][1:4] == b"\xff\xff\xff" and A[0][1] == 12, "AD structure: len byte 11, type 0xFF, company 0xFFFF, 12 bytes copied")
check(A[0][3][4] == 0x12 and tag_ok(A[0][3]), "recovery ad: ver1, flag bit1 set, MAC verifies against Python SipHash")
check("bootlog_clear" not in kinds(), "boot log not touched at boot")

print("\n[B] press inside the window: stop, then burst after the stop completes")
call("t_idle"); mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
c_press, i = call("t_edge", 1); print(f"  bc_on_edge(press)  {i:5d} insns ~{c_press:5d} cycles = {c_press/16:7.1f} us")
check("adv_stop" in kinds() and "burst_start" not in kinds(), "press stops the connectable advert first")
call("t_stopped")
A = adv_entries(); check(A and A[-1][0] == "burst_start" and A[-1][1] == 20 and A[-1][2] == 0, "then a 20 ms NON-connectable burst starts")
check(tag_ok(A[-1][3]) and A[-1][3][4] == 0x11 and A[-1][3][5] == 1, "burst ad: pressed flag, seq 1, MAC verifies")

print("\n[C] release, burst end, boot-log clear")
call("t_idle"); mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
c_rel, i = call("t_edge", 0); print(f"  bc_on_edge(release){i:5d} insns ~{c_rel:5d} cycles = {c_rel/16:7.1f} us")
A = adv_entries(); check(A and A[-1][0] == "adv_update" and A[-1][3][4] == 0x10 and A[-1][3][5] == 2 and tag_ok(A[-1][3]), "release updates the data in place: released, seq 2, MAC verifies")
mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
c, i = call("t_timer", 0); print(f"  bc_on_timer(burst) {i:5d} insns ~{c:5d} cycles = {c/16:7.1f} us")
check("adv_stop" in kinds(), "burst timer stops the radio")
mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
call("t_stopped")
check(kinds().count("bootlog_clear") == 1 and "idle" in kinds(), "after the radio is quiet: boot log cleared once, then idle")
mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
call("t_edge", 1); call("t_stopped"); call("t_edge", 0); call("t_timer", 0); call("t_stopped")
check("bootlog_clear" not in kinds(), "a second press never clears it again")

print("\n[D] SDK refuses fast NON_CONN: fallback to connectable")
call("t_init", KEYADDR, 0x33); call("t_ready"); call("t_timer", 1); call("t_stopped")   # window over
mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
call("t_edge", 1); call("t_failed")
A = adv_entries(); check(len(A) == 2 and A[0][2] == 0 and A[1][2] == 1, "burst_start(non-conn) then burst_start(connectable) after the refusal")

print("\n[E] failsafe: rapid clicks never enter it; the Control Point still does (task #19565)")
for n in (5, 10, 20):
    call("t_init", KEYADDR, 0x44); call("t_ready"); call("t_timer", 1); call("t_stopped")   # window closed
    mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
    for _ in range(n):
        call("t_edge", 1); call("t_edge", 0)
    check("failsafe" not in kinds(), f"{n} rapid clicks (no timer between them): enter_failsafe never called")
call("t_init", KEYADDR, 0x55); call("t_ready"); mu.mem_write(syms["g_nlog"], b"\0\0\0\0")      # window OPEN
call("t_cp", 0, 1)
check(kinds().count("failsafe") == 1, "Control Point [0x00] inside the window calls enter_failsafe once")
mu.mem_write(syms["g_nlog"], b"\0\0\0\0"); call("t_cp", 1, 1)
check("failsafe" not in kinds(), "Control Point with another opcode does nothing")
call("t_timer", 1); mu.mem_write(syms["g_nlog"], b"\0\0\0\0"); call("t_cp", 0, 1)
check("failsafe" not in kinds(), "Control Point [0x00] after the window closed does nothing")

print("\n[F] recovery window expiry and connection")
call("t_init", KEYADDR, 0x66); call("t_ready"); mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
call("t_conn"); call("t_timer", 1)
check("disconnect" in kinds(), "window expiring while connected asks for a disconnect")
mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
call("t_disc"); check("recovery_start" not in kinds() and "idle" in kinds(), "disconnect after the window does not re-advertise")
call("t_init", KEYADDR, 0x77); call("t_ready"); call("t_conn"); mu.mem_write(syms["g_nlog"], b"\0\0\0\0")
call("t_disc"); check("recovery_start" in kinds(), "disconnect inside the window re-opens the recovery advert")

print("\n[G] precompute off the latency path")
call("t_init", KEYADDR, 0x11); call("t_ready"); call("t_timer", 1); call("t_stopped")
c_nopre, i = call("t_edge", 1); print(f"  bc_on_edge(press), NO precomputed tag: ~{c_nopre} cycles = {c_nopre/16:.1f} us")
c_idle, i = call("t_idle"); print(f"  bc_idle_work (MAC) {i:5d} insns ~{c_idle:5d} cycles = {c_idle/16:7.1f} us")
open("m0_out.txt", "w").write(f"press_cycles {c_press}\nrel_cycles {c_rel}\nnopre_cycles {c_nopre}\ncode_bytes {len(img)}\nfails {fails}\n")
print("RESULT:", "PASS" if not fails else "FAIL"); sys.exit(1 if fails else 0)
