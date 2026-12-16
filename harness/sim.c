/* Discrete-event host simulation of the button-only firmware around ../src/button_core.c.
 * Virtual clock in microseconds. The SoC/radio is a TIMING+CHARGE MODEL, not an emulator:
 * constants are datasheet figures (PLAN.md) or flagged assumptions. What is exercised for
 * real is the firmware LOGIC (button_core.c), including the 30 s recovery window,
 * async radio stop, boot-log deferral, fallback to connectable, the failsafe recovery paths (there is NO click-count failsafe any more) and the boot nonce. */
#include "../include/button_core.h"
#include "../include/nonce.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

typedef struct {
    double debounce_us, wake_us, resume_us, advstart_us, cpu_edge_us, pdu_us, chgap_us;
    double i_sleep_ua, i_tx_ma, i_ramp_ma, i_cpu_ma, i_wake_ma, advdelay_max_us, stop_us, ready_us;
} P;
/* debounce 3 ms (BTN_DEBOUNCE_MS in user_app.c); stop_us: ROM cancel latency ASSUME */
static P prm = { 3000, 1100, 3000, 2000, 150, 256, 350, 2.7, 8.4, 5.6, 0.94, 1.5, 10000, 2000, 250000 };

typedef enum { A_NONE, A_RECOVERY, A_NONCONN, A_IND } advkind_t;
static double now_us, charge_uc, radio_on_us;
static advkind_t adv_kind; static int adv_running, adv_events, rec_events, nonconn_events;
static double adv_interval_us, next_adv_us, stop_at_us, fail_at_us;
static double timer_at_us[3];
static uint8_t cur_ad[31]; static uint8_t cur_len;
static int failsafe_calls, bootlog_calls, disconnect_calls, idle_calls;
static double first_pkt_us = -1, adv_stop_seen_us, press_t = 1e18;
static double cold_delay_us;                       /* extra delay of the first advert after sleep (wake-bug what-if) */
static int reject_fast_nonconn, lose_stop_cmp, lose_burst_timer;     /* emulate an SDK/ROM that clamps NON_CONN below 100 ms */
static unsigned rng = 12345;
static double frand(void) { rng = rng * 1664525u + 1013904223u; return (rng >> 8) / 16777216.0; }

void hal_adv_burst_start(const uint8_t *ad, uint8_t len, uint16_t ms, bool connectable) {
    if (reject_fast_nonconn && !connectable && ms < 100) { fail_at_us = now_us + 500; return; }
    memcpy(cur_ad, ad, len); cur_len = len; adv_running = 1; adv_kind = connectable ? A_IND : A_NONCONN;
    adv_interval_us = ms * 1000.0;
    next_adv_us = now_us + prm.advstart_us + frand() * prm.advdelay_max_us + cold_delay_us;
}
void hal_adv_recovery_start(const uint8_t *ad, uint8_t len) {
    memcpy(cur_ad, ad, len); cur_len = len; adv_running = 1; adv_kind = A_RECOVERY; adv_interval_us = 100e3;
    next_adv_us = now_us + prm.advstart_us + frand() * prm.advdelay_max_us;
}
void hal_adv_update(const uint8_t *ad, uint8_t len) { memcpy(cur_ad, ad, len); cur_len = len; }
void hal_adv_stop(void) { adv_running = 0; if (!lose_stop_cmp) stop_at_us = now_us + prm.stop_us; }
void hal_timer_arm(uint8_t id, uint32_t ms) { timer_at_us[id] = (lose_burst_timer && id == BC_T_BURST) ? -1 : now_us + ms * 1000.0; }
void hal_timer_cancel(uint8_t id) { timer_at_us[id] = -1; }
void hal_enter_failsafe(void) { failsafe_calls++; }
void hal_disconnect(void) { disconnect_calls++; }
void hal_bootlog_clear(void) { bootlog_calls++; }
void hal_idle(void) { idle_calls++; }

static void do_adv_event(void) {
    double t0 = now_us;
    double rx = (adv_kind == A_NONCONN) ? 0 : 300.0;     /* connectable: RX window per channel */
    charge_uc += prm.wake_us * prm.i_wake_ma / 1000.0;
    for (int ch = 0; ch < 3; ch++) {
        double pdu = (adv_kind == A_RECOVERY) ? 400 : prm.pdu_us;   /* + name in the PDU */
        charge_uc += pdu * prm.i_tx_ma / 1000.0 + rx * 5.6 / 1000.0;
        radio_on_us += pdu + rx;
        if (ch < 2) { charge_uc += prm.chgap_us * prm.i_ramp_ma / 1000.0; radio_on_us += prm.chgap_us; }
    }
    charge_uc += 600 * prm.i_cpu_ma / 1000.0;
    if (first_pkt_us < 0 && t0 >= press_t && adv_kind != A_RECOVERY) first_pkt_us = t0;
    adv_events++; if (adv_kind == A_RECOVERY) rec_events++; if (adv_kind == A_NONCONN) nonconn_events++;
}

typedef enum { E_PRESS, E_RELEASE, E_CONNECT, E_DISCONNECT } ekind_t;
typedef struct { double t_us; ekind_t k; } Ev;
static bc_t core;
static const uint8_t KEY[16] = {0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15};

static void reset_world(void) {
    now_us = charge_uc = radio_on_us = 0; adv_running = adv_events = rec_events = nonconn_events = 0;
    for (int i = 0; i < 3; i++) timer_at_us[i] = -1;
    failsafe_calls = bootlog_calls = disconnect_calls = idle_calls = 0;
    first_pkt_us = -1; cur_len = 0; stop_at_us = fail_at_us = -1; adv_kind = A_NONE;
    bc_init(&core, KEY, 0xA7);
}

typedef struct { double first_pkt_ms, radio_ms, charge_uc; int events; } Res;

/* boot=1: simulate power-up (stack ready after ready_us, recovery window runs). */
static Res run(const Ev *ed, int n, double end_us, int boot) {
    reset_world();
    int ei = 0; double press0 = -1; double ready_at = boot ? prm.ready_us : 1e18;
    if (!boot) { bc_on_stack_ready(&core); core.window_open = false; hal_timer_cancel(BC_T_WINDOW); }
    for (int i = 0; i < n; i++) if (ed[i].k == E_PRESS) { press0 = ed[i].t_us; break; }
    press_t = press0 < 0 ? 1e18 : press0;
    while (now_us < end_us) {
        double t = 1e18; int kind = -1, which = 0;
        if (ei < n) { double te = ed[ei].t_us + ((ed[ei].k <= E_RELEASE) ? prm.debounce_us + prm.wake_us + prm.resume_us : 0); t = te; kind = 0; }
        if (adv_running && next_adv_us < t) { t = next_adv_us; kind = 1; }
        for (int i = 0; i < 3; i++) if (timer_at_us[i] >= 0 && timer_at_us[i] < t) { t = timer_at_us[i]; kind = 2; which = i; }
        if (stop_at_us >= 0 && stop_at_us < t) { t = stop_at_us; kind = 3; }
        if (fail_at_us >= 0 && fail_at_us < t) { t = fail_at_us; kind = 4; }
        if (ready_at < t) { t = ready_at; kind = 5; }
        if (kind < 0 || t > end_us) break;
        now_us = t;
        if (kind == 0) {
            Ev e = ed[ei++];
            if (e.k <= E_RELEASE) {
                charge_uc += prm.wake_us * prm.i_wake_ma / 1000.0 + (prm.resume_us + prm.cpu_edge_us) * prm.i_cpu_ma / 1000.0;
                bc_on_edge(&core, e.k == E_PRESS);
                bc_idle_work(&core);
                charge_uc += 80 * prm.i_cpu_ma / 1000.0;
            } else if (e.k == E_CONNECT) { adv_running = 0; bc_on_connect(&core); }
            else bc_on_disconnect(&core);
        } else if (kind == 1) { do_adv_event(); next_adv_us = now_us + adv_interval_us + frand() * prm.advdelay_max_us; }
        else if (kind == 2) { timer_at_us[which] = -1; bc_on_timer(&core, which); }
        else if (kind == 3) { stop_at_us = -1; adv_stop_seen_us = now_us; bc_on_adv_stopped(&core); }
        else if (kind == 4) { fail_at_us = -1; bc_on_adv_failed(&core); }
        else { ready_at = 1e18; bc_on_stack_ready(&core); }
    }
    charge_uc += prm.i_sleep_ua * (end_us / 1e6);
    Res r = { first_pkt_us >= 0 ? (first_pkt_us - press0) / 1000.0 : -1, radio_on_us / 1000.0, charge_uc, adv_events };
    return r;
}

#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok:   %s\n", msg); } while (0)
static int fails;
static int verify_ad(const uint8_t *ad, uint16_t *seq, int *pressed, int *rec) {
    uint8_t exp[4]; uint16_t s = ad[5] | (ad[6] << 8);
    bc_mac(&core, s, ad[4], exp);
    *seq = s; *pressed = ad[4] & 1; *rec = (ad[4] >> 1) & 1;
    return memcmp(exp, ad + 8, 4) == 0;
}
#define S(x) ((x) * 1e6)

int main(int argc, char **argv) {
    if (argc > 1) prm.i_tx_ma = atof(argv[1]);      /* TX current override (mA), for the TX-power cost table */
    CHECK(bc_siphash24(KEY, (const uint8_t *)"", 0) == 0x726fdb47dd0e0e31ULL, "siphash24 reference vector");
    { uint8_t in[15]; for (int i = 0; i < 15; i++) in[i] = i;
      CHECK(bc_siphash24(KEY, in, 15) == 0xa129ca6149be45e5ULL, "siphash24 reference vector (15 bytes)"); }
    Ev tap[]  = { {S(60), E_PRESS}, {S(60) + 100e3, E_RELEASE} };
    Ev tapw[] = { {S(5),  E_PRESS}, {S(5) + 100e3, E_RELEASE} };
    Res r; uint16_t sq; int pr, rc;

    printf("\n[1] tap after the recovery window (t=60 s)\n");
    r = run(tap, 2, S(70), 1);
    CHECK(r.first_pkt_ms > 0 && r.first_pkt_ms < 22.0, "first advert on air < 22 ms after the press");
    CHECK(!adv_running && core.adv == BC_ADV_NONE, "radio off after the burst");
    { /* a 100 ms tap: the burst runs from the press to 100 ms + BC_BURST_MS; events are BC_FAST_MS + 0..10 ms apart (advDelay) */
      double span = 100.0 + BC_BURST_MS, lo = span / (BC_FAST_MS + 10.0) - 2, hi = span / BC_FAST_MS + 2;
      printf("  tap burst events: %d (expect %.0f-%.0f)\n", nonconn_events, lo, hi);
      CHECK(nonconn_events >= lo && nonconn_events <= hi, "tap burst event count matches BC_BURST_MS / BC_FAST_MS"); }
    CHECK(verify_ad(cur_ad, &sq, &pr, &rc) && sq == 2 && !pr && !rc, "last advert authenticates: seq=2 released, not recovery");
    CHECK(core.seq == 2, "seq counted press and release");

    printf("\n[2] boot: 30 s connectable recovery window, then silence\n");
    r = run(NULL, 0, S(40), 1);
    CHECK(rec_events > 200 && rec_events < 300, "recovery advert runs at ~100 ms for ~30 s (200-300 events)");
    CHECK(!adv_running && core.adv == BC_ADV_NONE && !core.window_open, "radio off and window closed after 30 s");
    CHECK(nonconn_events == 0, "no NON_CONN adverts during the window");
    CHECK(bootlog_calls == 0, "boot log NOT cleared at boot, no press");
    printf("  window cost: %.1f mC (events=%d)\n", (r.charge_uc - 2.7 * 40) / 1000.0, r.events);

    printf("\n[3] first press inside the window ends it and serves the press\n");
    r = run(tapw, 2, S(45), 1);
    CHECK(r.first_pkt_ms > 0 && r.first_pkt_ms < 40.0, "press served within 40 ms even though the recovery advert must be stopped first");
    printf("  press-to-first-PDU inside the window: %.1f ms (includes the ROM stop)\n", r.first_pkt_ms);
    CHECK(rec_events > 40, "recovery advert ran from ~0.25 s until the press at 5 s");
    CHECK(!core.window_open, "window closed by the press");
    CHECK(core.adv == BC_ADV_NONE && !adv_running, "radio off, recovery does not resume");
    CHECK(bootlog_calls == 1, "boot log cleared exactly once, after the first press's burst");
    { uint16_t s; int p, rr; CHECK(verify_ad(cur_ad, &s, &p, &rr) && s == 2 && !rr, "burst advert authenticates, recovery flag clear"); }

    printf("\n[4] boot log deferral across boots\n");
    run(NULL, 0, S(100), 1);
    CHECK(bootlog_calls == 0 && core.bootlog_pending, "no press: never cleared (an unproven image gets locked out by the boot counter)");
    run(tap, 2, S(70), 1);
    CHECK(bootlog_calls == 1 && !core.bootlog_pending, "first press: cleared once");
    { Ev two[] = { {S(60), E_PRESS}, {S(60.1), E_RELEASE}, {S(61), E_PRESS}, {S(61.1), E_RELEASE} };
      run(two, 4, S(70), 1); CHECK(bootlog_calls == 1, "second press does not clear again"); }

    printf("\n[5] idle 1 h after the window: only the sleep floor\n");
    Res r5 = run(NULL, 0, S(3600), 1);
    printf("  1 h total %.1f mC; floor %.1f mC\n", r5.charge_uc / 1000, 2.7 * 3600 / 1000);
    { Res a = run(NULL, 0, S(3600), 1), b = run(NULL, 0, S(7200), 1);
      CHECK(fabs((b.charge_uc - a.charge_uc) - 2.7 * 3600) < 1.0, "each extra idle hour costs exactly the sleep floor"); }

    printf("\n[6] held/stuck button 30 s after the window: capped\n");
    Ev held[] = { {S(60), E_PRESS} };
    run(held, 1, S(90), 1);
    CHECK(!adv_running && core.adv == BC_ADV_NONE, "held button stops advertising after the cap");
    CHECK(nonconn_events < (BC_HELD_MAX_MS + BC_BURST_MS) / BC_FAST_MS + 15, "held-button event count bounded");

    printf("\n[7] failsafe: rapid clicks NEVER enter it (task #19565); long hold and Control Point still do\n");
    /* Users click fast when presses seem missed. 5, 10, 20 clicks with every gap under 1.5 s, in and out of
     * the recovery window, at several paces including faster than a human can. */
    { static const int N[] = { 5, 6, 10, 20 };
      static const double GAP_US[] = { 1.4e6, 600e3, 300e3, 120e3 };      /* press-to-press */
      int bad = 0, runs = 0;
      for (unsigned ni = 0; ni < sizeof N / sizeof N[0]; ni++)
        for (unsigned gi = 0; gi < sizeof GAP_US / sizeof GAP_US[0]; gi++)
          for (int inwin = 0; inwin < 2; inwin++) {
              Ev ev[40]; double t0 = inwin ? S(3) : S(60);
              for (int i = 0; i < N[ni]; i++) {
                  ev[2*i]   = (Ev){ t0 + i * GAP_US[gi], E_PRESS };
                  ev[2*i+1] = (Ev){ t0 + i * GAP_US[gi] + 50e3, E_RELEASE };
              }
              run(ev, 2 * N[ni], t0 + N[ni] * GAP_US[gi] + S(10), 1);
              runs++; if (failsafe_calls != 0) bad++;
          }
      CHECK(bad == 0, "5, 6, 10, 20 clicks at 1.4 s / 0.6 s / 0.3 s / 0.12 s gaps, in and out of the window: enter_failsafe never called");
      printf("  %d rapid-click runs, %d entered failsafe\n", runs, bad); }
    { Ev mash[400]; for (int i = 0; i < 200; i++) { mash[2*i] = (Ev){ S(60) + i * 100e3, E_PRESS }; mash[2*i+1] = (Ev){ S(60) + i * 100e3 + 40e3, E_RELEASE }; }
      run(mash, 400, S(100), 1); CHECK(failsafe_calls == 0, "200 clicks at 10 per second: still never"); }
    /* Long hold: the silicon POR (not core logic). Model: a hold >= BC_POR_HOLD_MS reboots (bc_init again, window reopens). */
    CHECK(BC_POR_HOLD_MS >= 8000, "POR hold is at least 8 s nominal (63 x 128 ms = 8064 ms)");
    { int early = 0; for (double h = 2000; h <= 6000; h += 500) if (h >= BC_POR_HOLD_MS) early++;
      CHECK(early == 0, "a normal 2 to 6 s hold-to-talk never reaches the POR hold");
      CHECK(6000 * 1.25 < BC_POR_HOLD_MS, "even a 6 s hold with the RC32 clock 25 percent fast stays under it"); }
    { Ev h6[] = { {S(60), E_PRESS}, {S(66), E_RELEASE} };
      run(h6, 2, S(80), 1); CHECK(failsafe_calls == 0, "a 6 s hold calls no failsafe in the core"); }
    { Ev h9[] = { {S(60), E_PRESS}, {S(69), E_RELEASE} };
      run(h9, 2, S(80), 1); CHECK(failsafe_calls == 0, "a 9 s hold: the core itself never enters failsafe (the silicon POR just reboots)");
      bc_init(&core, KEY, 0x42);   /* what the POR reboot does */
      CHECK(core.window_open && bc_window_open(&core), "after the POR reboot the 30 s Control Point window is open again"); }
    /* Control Point: [0x00] inside the window -> failsafe; outside, wrong opcode, empty -> nothing. */
    { static const uint8_t z[1] = { 0x00 }, one[1] = { 0x01 };
      run(NULL, 0, S(10), 1);  bc_control_point(&core, z, 1);   CHECK(failsafe_calls == 1, "Control Point [0x00] inside the window enters failsafe");
      run(NULL, 0, S(10), 1);  bc_control_point(&core, one, 1); CHECK(failsafe_calls == 0, "Control Point with another opcode does nothing");
      run(NULL, 0, S(10), 1);  bc_control_point(&core, z, 0);   CHECK(failsafe_calls == 0, "empty Control Point write does nothing");
      run(NULL, 0, S(40), 1);  bc_control_point(&core, z, 1);   CHECK(failsafe_calls == 0, "Control Point [0x00] after the 30 s window does nothing"); }

    printf("\n[7b] boot nonce differs on every boot (entropy model)\n");
    { nonce_state_t st; uint8_t seen[256]; int i, bad, distinct;
      /* (a) the failure seen on the ring: every boot's entropy is IDENTICAL (deterministic rand after a warm reset) */
      memset(&st, 0xA5, sizeof st);                       /* power-up: junk retained RAM */
      uint8_t prev = nonce_next(&st, 0x1234, 0x5678, 0x9ABC); bad = 0;
      for (i = 0; i < 100000; i++) { uint8_t n = nonce_next(&st, 0x1234, 0x5678, 0x9ABC); if (n == prev) bad++; prev = n; }
      CHECK(bad == 0, "identical entropy every boot (the old bug): consecutive boots still never repeat (100000 boots)");
      memset(&st, 0xA5, sizeof st); memset(seen, 0, sizeof seen);
      for (i = 0; i < 256; i++) seen[nonce_next(&st, 0, 0, 0)] = 1;
      for (distinct = i = 0; i < 256; i++) distinct += seen[i];
      printf("  zero entropy, 256 boots: %d distinct values\n", distinct);
      CHECK(distinct >= 100, "even with zero entropy the nonce walks through many values, not one");
      /* (b) healthy entropy: uniform over 256, consecutive never equal */
      memset(&st, 0xA5, sizeof st); unsigned h[256] = {0}; bad = 0; prev = nonce_next(&st, rand(), rand(), rand());
      for (i = 0; i < 256000; i++) { uint8_t n = nonce_next(&st, (uint32_t)rand() * 2654435761u, (uint32_t)rand(), (uint32_t)rand()); h[n]++; if (n == prev) bad++; prev = n; }
      double chi = 0; for (i = 0; i < 256; i++) chi += (h[i] - 1000.0) * (h[i] - 1000.0) / 1000.0;
      printf("  random entropy, 256000 boots: chi2 = %.0f (255 dof, expect ~255 +- 23)\n", chi);
      CHECK(bad == 0, "random entropy: consecutive boots never repeat");
      CHECK(chi < 340, "random entropy: nonce uniform over 0..255");
      /* (c) a power-up in the middle (retained RAM lost): nonce comes from entropy alone, then the chain resumes */
      memset(&st, 0, sizeof st); uint8_t n1 = nonce_next(&st, 7, 8, 9); uint8_t n2 = nonce_next(&st, 7, 8, 9);
      CHECK(n1 != n2, "first boot after power-up differs from the next with identical entropy");
      CHECK(st.magic == NONCE_MAGIC && st.count == 2, "state validated and counting");
      /* (d) 226 repeated: the ring's observed nonce twice in a row can no longer happen */
      memset(&st, 0xA5, sizeof st); st.magic = NONCE_MAGIC; st.prev = 226; st.count = 7;
      bad = 0; for (i = 0; i < 100000; i++) { st.prev = 226; if (nonce_next(&st, rand(), rand(), rand()) == 226) bad++; }
      CHECK(bad == 0, "after a boot with nonce 226 the next boot is never 226 (100000 trials)"); }

    printf("\n[8] recovery entry via a connection\n");
    { Ev c1[] = { {S(10), E_CONNECT}, {S(12), E_DISCONNECT} };
      run(c1, 2, S(50), 1);
      CHECK(rec_events > 150, "disconnect inside the window: recovery advert restarts and runs to 30 s");
      CHECK(!adv_running && !core.window_open, "then closes"); }
    { Ev c2[] = { {S(10), E_CONNECT} };
      run(c2, 1, S(50), 1);
      CHECK(disconnect_calls == 1, "window expiring while connected asks the stack to disconnect"); }
    { Ev c3[] = { {S(10), E_CONNECT}, {S(35), E_DISCONNECT} };
      run(c3, 2, S(60), 1);
      CHECK(!adv_running && core.adv == BC_ADV_NONE, "disconnect after the window: no restart"); }
    { Ev c4[] = { {S(10), E_CONNECT}, {S(11), E_PRESS}, {S(11.1), E_RELEASE}, {S(20), E_DISCONNECT} };
      run(c4, 4, S(60), 1);
      CHECK(nonconn_events == 0, "a press while connected does not start a burst"); }

    printf("\n[9] press before the stack is ready (boot race)\n");
    { Ev early[] = { {50e3, E_PRESS}, {150e3, E_RELEASE} };
      run(early, 2, S(5), 1);
      CHECK(nonconn_events > 0, "burst is served once the stack is up");
      CHECK(!adv_running && core.adv == BC_ADV_NONE, "and it ends (stale want_burst does not run forever)"); }

    printf("\n[10] SDK clamps fast NON_CONN: fall back to connectable ADV_IND\n");
    reject_fast_nonconn = 1;
    r = run(tap, 2, S(70), 1);
    CHECK(core.fallback, "fallback engaged after the refused start");
    CHECK(adv_events > 10 && !adv_running, "burst still delivered (connectable) and ended");
    CHECK(adv_kind == A_IND, "burst went out as ADV_IND");
    reject_fast_nonconn = 0;

    printf("\n[10b] stop completion never arrives (stack glitch): the ring must not go deaf\n");
    lose_stop_cmp = 1;
    { Ev two[] = { {S(5), E_PRESS}, {S(5.1), E_RELEASE}, {S(8), E_PRESS}, {S(8.1), E_RELEASE} };
      run(two, 4, S(20), 1);
      CHECK(core.adv == BC_ADV_NONE && !adv_running, "state heals via the burst timer after a lost stop completion");
      CHECK(nonconn_events > 0, "a later press still produces a burst"); }
    lose_stop_cmp = 0;

    printf("\n[10c] burst timer lost (kernel timer glitch): radio stuck in a burst, the next press heals it\n");
    lose_burst_timer = 1;
    { Ev one[] = { {S(5), E_PRESS}, {S(5.1), E_RELEASE} };
      run(one, 2, S(60), 1);
      CHECK(adv_running && core.adv == BC_ADV_BURST, "burst never ends while its timer is lost (battery drain only, CPU still loops and feeds the watchdog)");
      CHECK(nonconn_events > 1000, "radio keeps advertising (the stuck state is observable, not silent)"); }
    lose_burst_timer = 0;
    { Ev heal[] = { {S(5), E_PRESS}, {S(5.1), E_RELEASE} };
      lose_burst_timer = 1; run(heal, 2, S(20), 1); lose_burst_timer = 0;
      /* same world, timer works again: a second press re-arms the burst timer and the burst ends 3 s after it */
      bc_on_edge(&core, true); bc_on_edge(&core, false);
      CHECK(timer_at_us[BC_T_BURST] > 0, "a later press re-arms the burst timer (state heals without a reboot)"); }

    printf("\n[11] 2000 random taps after the window: press to first PDU (ring side)\n");
    double v[2000];
    for (int i = 0; i < 2000; i++) { r = run(tap, 2, S(62), 1); v[i] = r.first_pkt_ms; }
    for (int i = 0; i < 2000; i++) for (int j = i + 1; j < 2000; j++) if (v[j] < v[i]) { double t = v[i]; v[i] = v[j]; v[j] = t; }
    printf("  min %.2f  p50 %.2f  p95 %.2f  max %.2f ms\n", v[0], v[1000], v[1900], v[1999]);
    CHECK(v[1999] < 25.0, "worst case first PDU < 25 ms (model)");

    printf("\n[12] per-tap cost\n");
    Res a = run(NULL, 0, S(70), 1), b = run(tap, 2, S(70), 1);   /* long enough for a 3 s burst to finish */
    double tap_uc = b.charge_uc - a.charge_uc;
    printf("  tap: %.3f mC\n", tap_uc / 1000);
    printf("\n[13] what-if: the BLE core is not awake when the press burst starts (first advert late by D)\n");
    printf("  Models a lost 'first edge': the press is registered but its adverts only start D ms late.\n");
    { double D[] = { 0, 20e3, 100e3, 300e3, 1e6, 3e6 };
      for (unsigned i = 0; i < sizeof D / sizeof D[0]; i++) {
          cold_delay_us = D[i]; r = run(tap, 2, S(70), 1); int ev = nonconn_events;
          printf("  D = %5.0f ms: first PDU %7.1f ms after press, %3d adverts sent (burst %d ms from last edge)\n", D[i] / 1000, r.first_pkt_ms, ev, BC_BURST_MS);
      }
      cold_delay_us = 0; }
    FILE *f = fopen("sim_out.txt", "w");
    fprintf(f, "tap_uc %.2f\nfirst_p50_ms %.3f\nfirst_p95_ms %.3f\n", tap_uc, v[1000], v[1900]);
    printf("TAP_UC %.2f BURST_MS %d FAST_MS %d TX_MA %.2f\n", tap_uc, BC_BURST_MS, BC_FAST_MS, prm.i_tx_ma);
    fclose(f);
    printf("\n%s (%d failures)\n", fails ? "SIM FAILED" : "SIM PASSED", fails);
    return fails != 0;
}
