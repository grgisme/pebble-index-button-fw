/* nonce: per-boot byte in the advert that tells the phone "the ring rebooted" (SDK-free, host-testable).
 *
 * Why this exists (task #19565): the old nonce was co_rand_byte() ^ (co_rand_byte() << 3). On the
 * DA14531/535 the SDK seeds rand() from the TRNG only when its retained flag (trng_state_val) is not
 * valid, i.e. after a real power-up. A warm reset (flash reset, POR-hold reboot, watchdog) keeps that
 * flag, skips the TRNG, and the generator restarts from the same ROM seed: the same first two outputs
 * every boot. The ring showed nonce 226 after a reflash, twice.
 *
 * Fix: keep the previous nonce and a boot counter in retained RAM that survives a warm reset (the
 * "retention_mem_area_uninit" section, guarded by a magic word), and pick
 *     nonce = previous + 1 + (entropy mod 255)      (mod 256)
 * so a boot ALWAYS differs from the one before it, whatever the entropy source returns, while the
 * entropy (rand words, which are TRNG-seeded after power-up, plus the BLE timebase and the counter)
 * makes it unpredictable. After a power-up the retained RAM is junk, the magic fails, and the nonce is
 * the entropy byte alone (and that boot's rand() has just been TRNG-seeded). */
#ifndef NONCE_H
#define NONCE_H
#include <stdint.h>

#define NONCE_MAGIC 0x4E4F4E43u   /* "NONC" */

typedef struct {
    uint32_t magic;
    uint32_t count;    /* boots since the last power-up */
    uint8_t  prev;
} nonce_state_t;

uint8_t nonce_next(nonce_state_t *st, uint32_t e0, uint32_t e1, uint32_t e2);
#endif
