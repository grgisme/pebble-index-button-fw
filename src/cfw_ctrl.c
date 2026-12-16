#include <cfw_ctrl.h>
#include <user_app.h>   /* enter_failsafe(), user_window_open() */

void cfw_ctrl_write(uint8_t conidx, const uint8_t *data, uint16_t len)
{
    (void)conidx;
    user_control_point(data, len);   /* honoured only while the 30 s window is open; 0x00 = failsafe */
}
