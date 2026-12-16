#ifndef CFW_CTRL_H_
#define CFW_CTRL_H_

#include <stdint.h>

/*
 * GATT Control Point, recovery only. The ring is connectable ONLY during the 30 s window
 * after a boot; a write of [0x00] then calls enter_failsafe() (same outcome as five fast
 * clicks, reachable with a dead button). Nothing else is implemented: no audio, no clip.
 * NO AUTHENTICATION (BLE security is compiled out): anyone in range within 30 s of a reboot
 * can send it. Accepted and documented in FLASH-CHECKLIST.md.
 */
void cfw_ctrl_write(uint8_t conidx, const uint8_t *data, uint16_t len);

#endif // CFW_CTRL_H_
