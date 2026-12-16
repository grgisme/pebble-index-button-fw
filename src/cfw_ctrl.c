#include <cfw_ctrl.h>
#include <user_app.h>   /* enter_failsafe(), user_window_open() */

void cfw_ctrl_write(uint8_t conidx, const uint8_t *data, uint16_t len)
{
    (void)conidx;
    /* Only reachable while connectable, i.e. inside the 30 s recovery window; the check is
     * belt and braces. Opcode 0x00 is the one and only command. */
    if (len == 0 || !user_window_open()) {
        return;
    }
    if (data[0] == 0x00) {
        enter_failsafe();
    }
}
