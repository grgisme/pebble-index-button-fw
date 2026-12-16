#ifndef USER_APP_H_
#define USER_APP_H_

#include <stdint.h>
#include <stdbool.h>
#include <gapc_task.h>

void app_on_init(void);

/* Recovery: invalidate the primary image, then reset -> failsafe. Runtime-read +
 * fail-safe (no-op if nothing validates). Shared by the NMI
 * handler (interrupts.c) and the GATT control point (cfw_ctrl.c). */
void enter_failsafe(void);

/* SDK callbacks, wired in user_callback_config.h. All forward into button_core. */
void user_advertise_operation(void);
void user_on_connection(uint8_t conidx, struct gapc_connection_req_ind const *param);
void user_on_disconnect(struct gapc_disconnect_ind const *param);
void user_on_adv_undirect_complete(uint8_t status);
void user_on_adv_nonconn_complete(uint8_t status);

/* True only during the 30 s connectable recovery window after a boot. */
bool user_window_open(void);
/* Control Point write: [0x00] enters failsafe, only inside the window (button_core.c). */
void user_control_point(const uint8_t *data, uint16_t len);

#endif // USER_APP_H_
