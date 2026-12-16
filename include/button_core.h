/* button_core: press-to-advert logic of the "button-only" Pebble Index firmware.
 * Pure C, no SDK includes: every hardware or stack touch goes through the hal_* functions
 * below, so the SAME file builds into the real DA14535 image (src/user_app.c maps the HAL
 * onto the Renesas SDK), the host sim and the Cortex-M0+ Unicorn harness (harness/).
 *
 * Advert layout (after the 3-byte Flags AD the ROM prepends):
 *   [len=11][0xFF][0xFF][0xFF] [ver<<4 | flags] [seq lo][seq hi] [boot] [mac0..mac3]
 *   flags bit0 = 1 pressed / 0 released; bit1 = 1 recovery window (connectable) advert.
 *   MAC = SipHash-2-4(key, boot || seq_lo || seq_hi || flagsbyte) truncated to 32 bits. */
#ifndef BUTTON_CORE_H
#define BUTTON_CORE_H
#include <stdint.h>
#include <stdbool.h>

#define BC_AD_LEN          12     /* bytes in the mfr AD structure incl. the len byte: len, 0xFF, company(2), 8 payload */
#ifndef BC_FAST_MS
#define BC_FAST_MS         20     /* advert interval during a burst (host sim may override with -D) */
#endif
#ifndef BC_BURST_MS
#define BC_BURST_MS        3000   /* burst length measured from the LAST edge (host sim may override with -D).
                                   * 3000 like the upstream community firmware; 300 missed too many presses (task #19565) */
#endif
/* No click-count failsafe: fast clicking (when presses seem missed) tripped the old 5-click gesture
 * by accident (task #19565). Recovery is the long hold (silicon POR), the 30 s Control Point window,
 * the watchdog and the boot-attempt counter. The hold must outlast any normal hold-to-talk (2 to 6 s). */
#define BC_POR_HOLD_TICKS  63     /* POR timer units of 128 ms (4096 RC32 periods): 63 * 128 = 8064 ms */
#define BC_POR_HOLD_MS     (BC_POR_HOLD_TICKS * 128)
#define BC_VER             1
#define BC_HELD_MAX_MS     3000   /* stop re-announcing a held button after this */
#define BC_STOP_GUARD_MS   50     /* a stop completion later than this is treated as lost */
#define BC_WINDOW_MS       30000  /* connectable recovery window after every reboot */
#define BC_FLAG_PRESSED    0x01
#define BC_FLAG_RECOVERY   0x02

enum { BC_T_BURST = 0, BC_T_WINDOW = 1 };   /* timer ids */
typedef enum { BC_ADV_NONE = 0, BC_ADV_RECOVERY, BC_ADV_BURST, BC_ADV_STOPPING } bc_adv_t;

typedef struct {
    uint8_t  key[16];
    uint16_t seq;            /* increments on every debounced edge, press and release */
    uint8_t  boot;           /* differs on every boot (nonce.c): lets the phone detect a reboot */
    bool     pressed;
    bc_adv_t adv;            /* what the radio is doing (or being told to stop doing) */
    bool     ready;          /* BLE stack + GATT db up: adverts may start */
    bool     want_burst;     /* a burst was asked for while the radio could not take it */
    bool     window_open;    /* the 30 s recovery window is still running */
    bool     connected;
    bool     fallback;       /* SDK refused fast NON_CONN: bursts go out as ADV_IND (connectable) */
    bool     bootlog_pending;/* boot-attempt log not cleared yet this boot */
    bool     bootlog_armed;  /* a real press happened: clear it when the radio goes quiet */
    uint8_t  held_ticks;     /* burst re-arms while the button stays down */
    uint8_t  next_tag[4];    /* precomputed MAC for seq+1 with the expected (alternate) flag */
    uint16_t next_tag_seq;
    uint8_t  next_tag_flags;
    bool     next_tag_valid;
    uint8_t  ad[BC_AD_LEN];
} bc_t;

/* ---- HAL the integrator provides ---- */
void hal_adv_burst_start(const uint8_t *ad, uint8_t len, uint16_t interval_ms, bool connectable);
void hal_adv_recovery_start(const uint8_t *ad, uint8_t len);   /* ADV_IND, ~100 ms, plus device name */
void hal_adv_update(const uint8_t *ad, uint8_t len);           /* new data, keep running */
void hal_adv_stop(void);                  /* ASYNC: the stack calls bc_on_adv_stopped() when done */
void hal_timer_arm(uint8_t id, uint32_t ms);   /* one-shot -> bc_on_timer(id) */
void hal_timer_cancel(uint8_t id);
void hal_enter_failsafe(void);            /* invalidate image byte + reset (validated, as stock CFW); only the Control Point calls it */
void hal_disconnect(void);
void hal_bootlog_clear(void);             /* erase+write the boot-attempt log (flash on, then off) */
void hal_idle(void);                      /* radio is quiet: allow extended sleep */

/* ---- core entry points ---- */
void bc_init(bc_t *c, const uint8_t key[16], uint8_t boot_nonce);   /* arms the 30 s window timer */
void bc_on_stack_ready(bc_t *c);          /* GATT db built: start the recovery advert (or a pending burst) */
void bc_on_edge(bc_t *c, bool pressed);   /* after debounce */
void bc_on_timer(bc_t *c, uint8_t id);
void bc_on_adv_stopped(bc_t *c);          /* stop completed (also: a burst timed out by the stack) */
void bc_on_adv_failed(bc_t *c);           /* a start was refused (e.g. 20 ms NON_CONN clamped) */
void bc_on_connect(bc_t *c);
void bc_on_disconnect(bc_t *c);
void bc_idle_work(bc_t *c);               /* precompute next MAC; run when radio is idle */
bool bc_may_sleep(const bc_t *c);         /* false while a burst or stop is in flight */
void bc_control_point(bc_t *c, const uint8_t *data, uint16_t len);   /* [0x00] inside the window -> failsafe */
bool bc_window_open(const bc_t *c);       /* Control Point writes are honoured only while true */

uint64_t bc_siphash24(const uint8_t key[16], const uint8_t *in, uint32_t len);
void bc_mac(const bc_t *c, uint16_t seq, uint8_t flags, uint8_t out4[4]);
#endif
