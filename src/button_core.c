#include "button_core.h"
#include <string.h>

static uint64_t rotl64(uint64_t x, int b) { return (x << b) | (x >> (64 - b)); }
#define SIPROUND do { \
    v0 += v1; v1 = rotl64(v1,13); v1 ^= v0; v0 = rotl64(v0,32); \
    v2 += v3; v3 = rotl64(v3,16); v3 ^= v2; \
    v0 += v3; v3 = rotl64(v3,21); v3 ^= v0; \
    v2 += v1; v1 = rotl64(v1,17); v1 ^= v2; v2 = rotl64(v2,32); } while (0)

static uint64_t ld64(const uint8_t *p) {
    uint64_t r = 0; for (int i = 7; i >= 0; i--) r = (r << 8) | p[i]; return r;
}

uint64_t bc_siphash24(const uint8_t key[16], const uint8_t *in, uint32_t len)
{
    uint64_t k0 = ld64(key), k1 = ld64(key + 8);
    uint64_t v0 = k0 ^ 0x736f6d6570736575ULL, v1 = k1 ^ 0x646f72616e646f6dULL;
    uint64_t v2 = k0 ^ 0x6c7967656e657261ULL, v3 = k1 ^ 0x7465646279746573ULL;
    uint32_t n = len & ~7u;
    for (uint32_t i = 0; i < n; i += 8) {
        uint64_t m = ld64(in + i);
        v3 ^= m; SIPROUND; SIPROUND; v0 ^= m;
    }
    uint64_t b = (uint64_t)len << 56;
    for (uint32_t i = 0; i < (len & 7u); i++) b |= (uint64_t)in[n + i] << (8 * i);
    v3 ^= b; SIPROUND; SIPROUND; v0 ^= b;
    v2 ^= 0xff; SIPROUND; SIPROUND; SIPROUND; SIPROUND;
    return v0 ^ v1 ^ v2 ^ v3;
}

/* MAC over (boot, seq, flags byte). 4 bytes: forgery needs about 2^31 blind tries on air at
 * 20 ms each; the phone also only accepts seq newer than the last one it saw. */
void bc_mac(const bc_t *c, uint16_t seq, uint8_t flags, uint8_t out4[4])
{
    uint8_t m[4] = { c->boot, (uint8_t)seq, (uint8_t)(seq >> 8), flags };
    uint64_t h = bc_siphash24(c->key, m, sizeof m);
    out4[0] = (uint8_t)h; out4[1] = (uint8_t)(h >> 8); out4[2] = (uint8_t)(h >> 16); out4[3] = (uint8_t)(h >> 24);
}

static void build_ad(bc_t *c, bool pressed, bool recovery)
{
    uint8_t flags = (uint8_t)((BC_VER << 4) | (pressed ? BC_FLAG_PRESSED : 0) | (recovery ? BC_FLAG_RECOVERY : 0));
    c->ad[0] = BC_AD_LEN - 1; c->ad[1] = 0xFF; c->ad[2] = 0xFF; c->ad[3] = 0xFF;
    c->ad[4] = flags; c->ad[5] = (uint8_t)c->seq; c->ad[6] = (uint8_t)(c->seq >> 8); c->ad[7] = c->boot;
    if (c->next_tag_valid && c->next_tag_seq == c->seq && c->next_tag_flags == flags)
        memcpy(&c->ad[8], c->next_tag, 4);          /* precomputed: no MAC on the latency path */
    else
        bc_mac(c, c->seq, flags, &c->ad[8]);        /* fallback: a missed edge broke the prediction */
    c->next_tag_valid = false;
}

void bc_init(bc_t *c, const uint8_t key[16], uint8_t boot_nonce)
{
    memset(c, 0, sizeof *c);
    memcpy(c->key, key, 16);
    c->boot = boot_nonce;
    c->bootlog_pending = true;       /* cleared only after the first real press */
    c->window_open = true;
    build_ad(c, false, true);
    hal_timer_arm(BC_T_WINDOW, BC_WINDOW_MS);
}

void bc_idle_work(bc_t *c)
{
    if (c->next_tag_valid) return;
    uint16_t s = (uint16_t)(c->seq + 1);
    uint8_t fl = (uint8_t)((BC_VER << 4) | (c->pressed ? 0 : BC_FLAG_PRESSED));   /* edges alternate */
    bc_mac(c, s, fl, c->next_tag);
    c->next_tag_seq = s; c->next_tag_flags = fl; c->next_tag_valid = true;
}

static void start_burst(bc_t *c)
{
    hal_adv_burst_start(c->ad, BC_AD_LEN, BC_FAST_MS, c->fallback);
    c->adv = BC_ADV_BURST;
    c->want_burst = false;
    hal_timer_cancel(BC_T_BURST);
    hal_timer_arm(BC_T_BURST, BC_BURST_MS);
}

/* The stop is asynchronous. If its completion is ever lost the ring must not sit in
 * STOPPING (deaf to presses): the guard timer below declares it stopped after BC_STOP_GUARD_MS. */
static void stop_radio(bc_t *c)
{
    hal_adv_stop();
    c->adv = BC_ADV_STOPPING;
    hal_timer_cancel(BC_T_BURST);
    hal_timer_arm(BC_T_BURST, BC_STOP_GUARD_MS);
}

static void start_recovery(bc_t *c)
{
    build_ad(c, c->pressed, true);
    hal_adv_recovery_start(c->ad, BC_AD_LEN);
    c->adv = BC_ADV_RECOVERY;
}

void bc_on_stack_ready(bc_t *c)
{
    c->ready = true;
    if (c->connected || c->adv != BC_ADV_NONE) return;
    if (c->want_burst) start_burst(c);                 /* a press beat the stack: serve it */
    else if (c->window_open) start_recovery(c);
    else hal_idle();
}

void bc_on_edge(bc_t *c, bool pressed)
{
    if (pressed == c->pressed) return;           /* spurious: pin did not actually change */
    c->pressed = pressed;
    c->seq++;
    build_ad(c, pressed, false);

    if (pressed) {
        c->held_ticks = 0;
        if (c->bootlog_pending) c->bootlog_armed = true;      /* a real press: the app is alive */
    }

    if (c->connected) return;                    /* a link owns the radio; the ad is staged */

    if (!c->ready) { c->want_burst = true; return; }   /* served by bc_on_stack_ready */
    switch (c->adv) {
    case BC_ADV_NONE:      start_burst(c); break;
    case BC_ADV_BURST:
        hal_adv_update(c->ad, BC_AD_LEN);
        hal_timer_cancel(BC_T_BURST);            /* burst ends BC_BURST_MS after the LAST edge */
        hal_timer_arm(BC_T_BURST, BC_BURST_MS);
        break;
    case BC_ADV_RECOVERY:  /* a press ends the window: the ring is demonstrably alive */
        c->window_open = false; hal_timer_cancel(BC_T_WINDOW);
        c->want_burst = true; stop_radio(c); break;
    case BC_ADV_STOPPING:  c->want_burst = true; break;
    }
}

static void quiet(bc_t *c);

void bc_on_timer(bc_t *c, uint8_t id)
{
    if (id == BC_T_WINDOW) {
        c->window_open = false;
        if (c->connected) hal_disconnect();
        else if (c->adv == BC_ADV_RECOVERY) { c->want_burst = false; stop_radio(c); }
        return;
    }
    /* BC_T_BURST (doubles as the stop guard). A lost stop completion heals here. */
    if (c->adv == BC_ADV_STOPPING) {
        if (c->want_burst && !c->connected) start_burst(c); else quiet(c);
        return;
    }
    /* A held/stuck button keeps re-announcing for up to BC_HELD_MAX_MS, then
     * goes quiet so a jammed button cannot drain the cell at the burst rate. */
    if (c->pressed && (uint32_t)(c->held_ticks + 1) * BC_BURST_MS < BC_HELD_MAX_MS) {
        c->held_ticks++;
        hal_timer_arm(BC_T_BURST, BC_BURST_MS);
        return;
    }
    c->want_burst = false;
    if (c->adv == BC_ADV_BURST) stop_radio(c);
}

static void quiet(bc_t *c)
{
    c->adv = BC_ADV_NONE;
    hal_timer_cancel(BC_T_BURST);
    if (c->bootlog_armed) { c->bootlog_armed = c->bootlog_pending = false; hal_bootlog_clear(); }
    hal_idle();
}

void bc_on_adv_stopped(bc_t *c)
{
    if (c->adv == BC_ADV_STOPPING && c->want_burst && !c->connected) { start_burst(c); return; }
    quiet(c);
}

void bc_on_adv_failed(bc_t *c)
{
    if (c->adv == BC_ADV_BURST && !c->fallback) {      /* SDK clamped fast NON_CONN: go connectable */
        c->fallback = true;
        start_burst(c);
        return;
    }
    quiet(c);
}

void bc_on_connect(bc_t *c)
{
    c->connected = true;
    c->adv = BC_ADV_NONE;
    c->want_burst = false;
    hal_timer_cancel(BC_T_BURST);
}

void bc_on_disconnect(bc_t *c)
{
    c->connected = false;
    c->adv = BC_ADV_NONE;
    if (c->window_open && c->ready) start_recovery(c);   /* window still running: stay reachable */
    else hal_idle();
}

bool bc_may_sleep(const bc_t *c) { return c->adv == BC_ADV_NONE && !c->connected; }
bool bc_window_open(const bc_t *c) { return c->window_open; }

/* Control Point write (GATT, only reachable while the recovery advert is connectable).
 * 0x00 = enter failsafe. Honoured only inside the 30 s window; anything else is ignored. */
void bc_control_point(bc_t *c, const uint8_t *data, uint16_t len)
{
    if (len == 0 || !c->window_open) return;
    if (data[0] == 0x00) hal_enter_failsafe();
}
