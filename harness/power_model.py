#!/usr/bin/env python3
"""Battery-life and press-to-phone latency model for the button-only Pebble Index firmware.
Every constant is tagged DS (datasheet R18DS0051EE0320 rev 3.2, Table 4), SIM (harness/sim.c),
M0 (measured under Unicorn) or ASSUME (needs a bench measurement). Nothing here is measured on a ring."""
import random, statistics, sys
random.seed(7)

# ---- cell ----
CELL_MAH = 56.0          # ~56 mAh non-rechargeable, 1.6 V
USABLE   = 0.80          # ASSUME: boost needs VBAT_LOW >= 1.2 V; cell sags near end of life
Q_USABLE_UC = CELL_MAH * USABLE * 3.6e3 * 1e3   # uC

# ---- currents (boost config, VBAT 1.5 V: a 1.6 V cell cannot run buck, which needs >= 1.8 V) ----
I_SLEEP_64K = 2.7   # uA DS IBAT_LOW_EXSLP_64kB
I_SLEEP_32K = 2.1   # uA DS IBAT_LOW_EXSLP_32kB (only if the image + stack fit one RAM bank: unproven)
I_DEEP_0K   = 1.5   # uA DS IBAT_LOW_DPSLP_0kB (stock "dark" state, assumed; boot reloads from flash)
I_TX, I_RX, I_CPU, I_WAKE = 8.4, 5.6, 0.94, 1.5   # mA DS, DS, DS, ASSUME

def adv_event_uc(pdu_bytes, rx_us, gap_us=350, wake_us=1100, cpu_us=600):
    tx = pdu_bytes * 8.0
    q = 3 * tx * I_TX + 3 * rx_us * I_RX + 2 * gap_us * I_RX + wake_us * I_WAKE + cpu_us * I_CPU
    return q / 1000.0

# PDU sizes: preamble 1 + AA 4 + hdr 2 + AdvA 6 + AdvData + CRC 3
EV_NONCONN = adv_event_uc(1 + 4 + 2 + 6 + 16 + 3, rx_us=0)        # proposal: flags3 + mfr13, no scan window
EV_CFW     = adv_event_uc(1 + 4 + 2 + 6 + 28 + 3, rx_us=300)      # today's CFW: ADV_IND + name, listens for SCAN_REQ/CONNECT_REQ
EV_STOCK   = adv_event_uc(1 + 4 + 2 + 6 + 29 + 3, rx_us=300)      # stock: ADV_IND, UUID128 + name + mfr (ASSUME same shape)

def burst_uc(events, ev_uc, extra_uc=0): return events * ev_uc + extra_uc

# per-press charge (uC)
sim = dict(l.split() for l in open("sim_out.txt"))
PRESS_PROPOSAL = float(sim["tap_uc"])                       # SIM: tap, 16 events @20 ms, incl wake/CPU
LED_BLINK_UC   = 100e-3 * 3000                              # CFW blinks LED 100 ms at ~3 mA (README/board_config.h comment)
PRESS_CFW      = burst_uc(46, EV_CFW, LED_BLINK_UC + 400)   # 3 s burst @ 40-80 ms (~65 ms avg), + LED + ~0.4 mC flash/led housekeeping ASSUME
# stock: ASSUME wake from dark = full boot from SPI flash (~60 ms @ ~4 mA) then ~180 s awake advertising at ~1.3 s (index01-rs: sleeps after ~3 min idle; the phone app sees 1.3 s p50 gaps)
PRESS_STOCK    = burst_uc(180 / 1.3, EV_STOCK, 60e-3 * 4000)

def life_days(i_sleep_ua, press_uc, presses_per_day):
    q_day_uc = i_sleep_ua * 86400 + press_uc * presses_per_day
    return Q_USABLE_UC / q_day_uc

print(f"charge per advertising event: proposal {EV_NONCONN:.1f} uC | today's CFW {EV_CFW:.1f} uC | stock {EV_STOCK:.1f} uC")
print(f"charge per press:  proposal {PRESS_PROPOSAL/1000:.2f} mC | today's CFW {PRESS_CFW/1000:.2f} mC | stock (assumed) {PRESS_STOCK/1000:.2f} mC")
print(f"usable cell charge: {Q_USABLE_UC/1e6:.1f} C ({CELL_MAH*USABLE:.0f} mAh)\n")
print("battery life in YEARS (sleep floor + presses; excludes cell self-discharge, assume ~1-2 %/yr extra):")
print(f"{'presses/day':>12} | {'proposal 64kB':>13} | {'proposal 32kB':>13} | {'today CFW':>9} | {'stock (assumed)':>15}")
for n in (10, 50, 200, 1000):
    f = lambda s, p: life_days(s, p, n) / 365
    print(f"{n:>12} | {f(I_SLEEP_64K, PRESS_PROPOSAL):>13.2f} | {f(I_SLEEP_32K, PRESS_PROPOSAL):>13.2f} | {f(I_SLEEP_64K, PRESS_CFW):>9.2f} | {f(I_DEEP_0K, PRESS_STOCK):>15.2f}")
print(f"\nsleep-floor-only life: 64kB {life_days(I_SLEEP_64K,0,0)/365:.2f} y, 32kB {life_days(I_SLEEP_32K,0,0)/365:.2f} y, deep sleep 0kB {life_days(I_DEEP_0K,0,0)/365:.2f} y")
print("press-cost share of total at 50/day: proposal %.0f %%" % (100 * PRESS_PROPOSAL * 50 / (PRESS_PROPOSAL * 50 + I_SLEEP_64K * 86400)))

# ---- burst design sweep: interval / duration -> charge per tap, expected events, miss probability ----
print("\nburst design sweep (per tap, 100 ms hold; P(miss) = phone hears none of the PDUs on its channel, per-PDU loss 20 %):")
print(f"{'interval':>8} {'burst':>6} {'events':>6} {'mC/tap':>7} {'P(miss)':>9}")
for iv in (20, 30, 50, 100):
    for dur in (200, 300, 500):
        ev = int((100 + dur) / iv) + 1
        q = ev * EV_NONCONN / 1000
        print(f"{iv:>6}ms {dur:>4}ms {ev:>6} {q:>7.2f} {0.2**ev:>9.1e}")

# ---- latency Monte Carlo (ring + phone) ----
def phone_delay_ms():     # ASSUME: controller->HCI->Android BT stack->binder->app callback, LOW_LATENCY scan, 10-40 ms
    return random.uniform(10, 40)
def trial(debounce, wake_resume, adv_iv, loss=0.2, first_extra=0.0, adv_delay=10.0, scanner_on=1.0):
    # ring: press -> debounce -> wake+resume (SIM) -> advert start (2 ms) -> first event after advDelay 0..10 ms
    t = debounce + wake_resume + 2.0 + random.uniform(0, adv_delay) + first_extra
    # the phone scanner sits on ONE of 3 channels (windowed rotation): PDU k of each event is on ch 37,38,39 at +0,+0.6,+1.2 ms
    ch = random.randrange(3); t += 0.6 * ch
    while random.random() < loss:             # PDU lost on that channel (interference/phone busy): next event
        t += adv_iv + random.uniform(0, adv_delay)
    return t + phone_delay_ms()

N = 20000
def pct(v, p): return sorted(v)[int(len(v) * p) - 1]
prop = [trial(2.0, 1.1 + 3.0, 20.0) for _ in range(N)]
# today's CFW: counts the click on RELEASE (tap ~100 ms, ASSUME), debounce 20 ms, 40-80 ms interval, connectable
cfw = [100.0 + trial(20.0, 1.1 + 3.0, 60.0, adv_delay=10.0) for _ in range(N)]
print("\npress-to-phone-app-callback latency (ms), Monte Carlo (ring timing from SIM+DS, phone side ASSUMED 10-40 ms, 20 % PDU loss):")
for name, v in (("proposal (announce on press edge)", prop), ("today's CFW (clicks on release, 100 ms tap)", cfw)):
    print(f"  {name:<46} p50 {pct(v,.5):6.0f}  p95 {pct(v,.95):6.0f}  p99 {pct(v,.99):6.0f}")
print("  stock firmware as seen by the phone app (measured): advert gaps p50 1300, p95 4200")
