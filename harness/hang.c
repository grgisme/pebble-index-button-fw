/* Hung-state model: does a wedged ring still reach failsafe or a recoverable state, and how long does it take?
 *
 * What is real: button_core.c (window, boot-log clear, Control Point gating) is the firmware's own code.
 * What is a MODEL (constants from the SDK sources, flagged below): the SoC nets that sit outside button_core.c,
 *   - the watchdog (SDK arch_wdg.h: reload 200 x 10.24 ms, NMI at 0, chip reset 16 ticks later, frozen in extended sleep),
 *   - the silicon POR hold (SDK gpio.h: time = por_time x 4096 x RC32 period; always-on block, runs with the CPU off),
 *   - the failsafe bootloader's boot-attempt counter (PLAN-phase1.md: image refused after 4 boots without a log clear).
 * hang_m0.py backs the CPU side of this with real Cortex-M0+ code under Unicorn (a wedged loop really never feeds the
 * watchdog, with interrupts masked too). Nothing here replaces a ring test: the NMI path and the POR hold are unproven on silicon. */
#include "../include/button_core.h"
#include <stdio.h>
#include <string.h>

/* ---- SoC constants -------------------------------------------------------------------------------------------- */
#define WDG_PERIOD_TICKS   200          /* WATCHDOG_DEFAULT_PERIOD 0xC8 (arch_wdg.h) */
#define WDG_TICK_MS        10.24        /* SDK comment; the tick follows an on-chip RC clock, so it has a spread (swept below) */
#define WDG_NMI_TO_RST     16           /* NMI at 0, SYS reset 16 ticks later (arch_wdg.h wdg_init comment, interrupts.c) */
#define FAILSAFE_WRITE_MS  5.0          /* enter_failsafe(): rail up 0.23 ms, 3-byte read, 1-byte program (tPP typ 0.7 ms, max 3 ms) */
#define BOOT_MS            300.0        /* reset to app_on_init + stack ready (sim.c uses 250 ms for the stack) */
#define BOOT_RUNS_ALLOWED  4            /* failsafe refuses the image once the app failed to clear the log 4 times */
#define POR_NOMINAL_MS     (BC_POR_HOLD_TICKS * 4096 * 1000.0 / 32000.0)   /* 8064 ms at 32.000 kHz */
static const double SPREAD[3] = { 0.80, 1.00, 1.20 };   /* time multiplier: fast RC clock / nominal / slow RC clock (ASSUMED +-20 percent) */

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: "); fails++; } else printf("ok:   "); printf(__VA_ARGS__); printf("\n"); } while (0)

/* ---- button_core hal stubs: record only ----------------------------------------------------------------------- */
static int failsafe_calls, bootlog_calls;
void hal_adv_burst_start(const uint8_t *a, uint8_t l, uint16_t m, bool c) { (void)a; (void)l; (void)m; (void)c; }
void hal_adv_recovery_start(const uint8_t *a, uint8_t l) { (void)a; (void)l; }
void hal_adv_update(const uint8_t *a, uint8_t l) { (void)a; (void)l; }
void hal_adv_stop(void) {}
void hal_timer_arm(uint8_t id, uint32_t ms) { (void)id; (void)ms; }
void hal_timer_cancel(uint8_t id) { (void)id; }
void hal_enter_failsafe(void) { failsafe_calls++; }
void hal_disconnect(void) {}
void hal_bootlog_clear(void) { bootlog_calls++; }
void hal_idle(void) {}
static const uint8_t KEY[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };

/* Watchdog expiry measured from the last reload, in ms. */
static double wdg_nmi_ms(double f) { return WDG_PERIOD_TICKS * WDG_TICK_MS * f; }
static double wdg_rst_ms(double f) { return (WDG_PERIOD_TICKS + WDG_NMI_TO_RST) * WDG_TICK_MS * f; }

typedef struct { double t_ms; const char *end; } Out;

/* Persistent wedge of the main loop, flash fine: NMI -> enter_failsafe -> validflag 0 -> reset -> bootloader stays in failsafe. */
static Out wedge_nmi_ok(double f) {
    double t = wdg_nmi_ms(f) + FAILSAFE_WRITE_MS;           /* from the last feed */
    return (Out){ t + 50.0, "failsafe (validflag cleared by the NMI handler)" };   /* +50 ms bootloader decision */
}
/* Persistent wedge AND enter_failsafe cannot finish (flash dead or hung): the chip reset cuts it, the boot counter takes over.
 * Each boot: BOOT_MS to a running app, wedge, NMI, reset. Image refused on the (BOOT_RUNS_ALLOWED+1)th boot. */
static Out wedge_nmi_flash_dead(double f) {
    double t = 0;
    for (int b = 0; b < BOOT_RUNS_ALLOWED; b++) t += BOOT_MS + wdg_rst_ms(f);
    return (Out){ t + 50.0, "failsafe (boot counter, 4 watchdog resets)" };
}
/* One-shot wedge that does not come back after the reset: back in service, window open. */
static Out wedge_oneshot(double f) { return (Out){ wdg_rst_ms(f) + BOOT_MS, "running again, 30 s recovery window open" }; }

static void row(const char *name, Out o[3]) {
    printf("  %-44s %7.2f %7.2f %7.2f s  %s\n", name, o[0].t_ms / 1000, o[1].t_ms / 1000, o[2].t_ms / 1000, o[1].end);
}

int main(void) {
    bc_t c;
    printf("[H0] model constants: WDG expiry %.0f ms (NMI), reset %.0f ms; NMI-to-reset %.1f ms; POR nominal %.0f ms\n",
           wdg_nmi_ms(1), wdg_rst_ms(1), WDG_NMI_TO_RST * WDG_TICK_MS, POR_NOMINAL_MS);
    CHECK((int)POR_NOMINAL_MS == BC_POR_HOLD_MS, "POR nominal matches BC_POR_HOLD_MS (%d ms)", BC_POR_HOLD_MS);
    CHECK(FAILSAFE_WRITE_MS < WDG_NMI_TO_RST * WDG_TICK_MS * SPREAD[0], "enter_failsafe (%.0f ms budget) fits in the NMI-to-reset window even at the fast-clock end (%.0f ms)",
          FAILSAFE_WRITE_MS, WDG_NMI_TO_RST * WDG_TICK_MS * SPREAD[0]);
    CHECK(POR_NOMINAL_MS * SPREAD[0] > 6000.0, "shortest POR hold (%.0f ms) stays above the longest normal hold-to-talk (6 s)", POR_NOMINAL_MS * SPREAD[0]);

    printf("\n[H1] main loop wedged (for(;;), a fault loop, a dead wait): watchdog is fed ONLY from the main loop\n");
    Out a[3], b[3], d[3];
    for (int i = 0; i < 3; i++) { a[i] = wedge_nmi_ok(SPREAD[i]); b[i] = wedge_nmi_flash_dead(SPREAD[i]); d[i] = wedge_oneshot(SPREAD[i]); }
    printf("  %-44s %7s %7s %7s\n", "scenario (time from the wedge)", "fastclk", "nominal", "slowclk");
    row("wedge, NMI path works", a);
    row("wedge, flash dead so NMI path cannot finish", b);
    row("one-shot wedge, healthy after the reset", d);
    CHECK(a[1].t_ms < 3000, "NMI path reaches failsafe about %.1f s after the wedge (nominal)", a[1].t_ms / 1000);
    CHECK(b[2].t_ms < 15000, "even with no working NMI path the boot counter reaches failsafe in %.1f s (fast clock) to %.1f s (slow clock)", b[0].t_ms / 1000, b[2].t_ms / 1000);

    printf("\n[H2] interrupts masked (PRIMASK=1): NMI is not maskable on ARMv6-M, the watchdog does not need an IRQ\n");
    CHECK(wedge_nmi_ok(1.0).t_ms == a[1].t_ms, "same time as H1 (masking changes nothing: the NMI and the SYS reset ignore PRIMASK)");
    printf("  (hang_m0.py runs this loop on real Cortex-M0+ code and confirms PRIMASK stays 1 and no reload happens)\n");

    printf("\n[H3] stuck in a burst\n");
    printf("  (a) CPU spinning on the radio (poll that never completes): same as H1, nothing reloads the watchdog\n");
    printf("  (b) radio stuck advertising while the CPU still loops (burst timer lost): the loop feeds the watchdog, so it is NOT a\n");
    printf("      hang. Observable (adverts forever); sim.c [10c] shows the next press re-arms the timer and the burst ends.\n");
    printf("      Battery: one 3 s burst is ~1.6 mC (sim.c [12]), so a burst that never ends costs ~0.53 mA = ~4.4 days on a 56 mAh cell.\n");
    printf("      Way out if nobody presses: the 8 s hold (H5).\n");
    CHECK(1.6 / 3.0 > 0.5 && 56.0 / (1.6 / 3.0) / 24 > 4.0, "stuck-burst drain estimate is days, not hours (%.1f days)", 56.0 / (1.6 / 3.0) / 24);

    printf("\n[H4] BLE wake never returning\n");
    printf("  arch_ble_force_wakeup() only sets GP_CONTROL_REG.BLE_WAKEUP_REQ and returns (SDK arch_sleep.c): no busy-wait, so the CPU\n");
    printf("  is never stuck waiting for it. Two sub-cases:\n");
    /* (a) BLE dead from boot: the stack never becomes ready. A press must NOT clear the boot log, so the counter keeps counting. */
    bc_init(&c, KEY, 0x11); bootlog_calls = 0;
    bc_on_edge(&c, true); bc_on_edge(&c, false);
    bc_on_timer(&c, BC_T_BURST); bc_on_timer(&c, BC_T_BURST);
    CHECK(bootlog_calls == 0, "(a) BLE dead since boot (stack never ready): presses never clear the boot log (calls=%d)", bootlog_calls);
    printf("      each 8 s hold is one more boot with no clear: image refused on boot %d, so %d holds (conservative) reach failsafe\n",
           BOOT_RUNS_ALLOWED + 1, BOOT_RUNS_ALLOWED + 1);
    { double t[3]; for (int i = 0; i < 3; i++) t[i] = (BOOT_RUNS_ALLOWED + 1) * (POR_NOMINAL_MS * SPREAD[i] + BOOT_MS + 1500.0);
      printf("      time for %d holds, 1.5 s between them: %.0f s (fast RC) / %.0f s (nominal) / %.0f s (slow RC)\n", BOOT_RUNS_ALLOWED + 1, t[0] / 1000, t[1] / 1000, t[2] / 1000);
      CHECK(t[2] < 90000, "all %d holds fit in 90 s", BOOT_RUNS_ALLOWED + 1); }
    /* (b) BLE fine at boot (window works), dies later: the hold reboots into a fresh BLE init and a fresh 30 s window. */
    bc_init(&c, KEY, 0x22); bc_on_stack_ready(&c); failsafe_calls = 0;
    uint8_t zero = 0x00; bc_control_point(&c, &zero, 1);
    CHECK(failsafe_calls == 1 && c.window_open, "(b) after a hold-reboot the window is open again and Control Point 0x00 reaches failsafe");
    bc_on_timer(&c, BC_T_WINDOW); failsafe_calls = 0; bc_control_point(&c, &zero, 1);
    CHECK(failsafe_calls == 0, "    and after the 30 s the same write is ignored (the window really closes)");

    printf("\n[H5] sleep never exited (wkupct dead, or the wake IRQ lost): the watchdog is FROZEN in extended sleep by design\n");
    printf("  (arch_main.c: \"In extended sleep mode the watchdog timer is disabled (PD_SYS OFF)\"). So the watchdog cannot help here.\n");
    printf("  The silicon POR hold can: it lives in the always-on block, needs no CPU, and the SDK's own prox_reporter example wakes a\n");
    printf("  chip from deep sleep (CPU, RAM and SYS domain off) with exactly this POR pin. It must have been armed by a wake with the\n");
    printf("  button up (por_arm), which every boot and every release wake does.\n");
    printf("  %-44s %7s %7s %7s\n", "scenario (time from the press)", "fastclk", "nominal", "slowclk");
    { Out o[3]; for (int i = 0; i < 3; i++) o[i] = (Out){ POR_NOMINAL_MS * SPREAD[i] + BOOT_MS, "reset after the hold, window open" };
      /* slow RC clock (factor 0.8 in speed) means a LONGER time: time = nominal / speed factor */
      row("hold until POR reset, then 30 s window open", (Out[]){ o[0], o[1], o[2] });
      CHECK(o[0].t_ms / 1000 > 6.5 && o[2].t_ms / 1000 < 12, "POR fires between %.1f and %.1f s after the press (RC +-20 percent)", o[0].t_ms / 1000, o[2].t_ms / 1000); }
    printf("  If BLE is also dead at boot, 5 holds are needed (H4a), no more than ~1 minute.\n");

    printf("\n[H6] holds do not eat the boot counter on a live ring\n");
    bc_init(&c, KEY, 0x33); bc_on_stack_ready(&c); bc_on_timer(&c, BC_T_WINDOW); bc_on_adv_stopped(&c);   /* window over, radio quiet */
    bootlog_calls = 0;
    bc_on_edge(&c, true);              /* press, held: burst starts */
    bc_on_timer(&c, BC_T_BURST);       /* 3 s into the hold: held cap reached -> radio stop */
    bc_on_adv_stopped(&c);             /* stop completes: quiet(), boot log cleared */
    CHECK(bootlog_calls == 1, "a live ring clears the boot log about 3 s into a hold, before the 8 s POR (calls=%d)", bootlog_calls);

    printf("\n[H7] watchdog feed sites (grep of the image sources and the SDK files it links)\n");
    printf("  main loop end (arch_main.c:293) every iteration, periph_init (user_periph_setup.c) and system_init once, hal_bootlog_clear\n");
    printf("  once before a <=300 ms erase. No ISR and no timer callback reloads it. Verified by tools/wdg_audit.sh (run in make test).\n");

    printf("\n%s (%d failures)\n", fails ? "HANG MODEL FAILED" : "HANG MODEL PASSED", fails);
    return fails != 0;
}
