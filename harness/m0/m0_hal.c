/* HAL stubs for the Cortex-M0+ Unicorn run: each call records its arguments in a RAM log. */
#include "../../include/button_core.h"
#include <string.h>
struct logent { uint32_t kind, a, b; uint8_t ad[16]; };
struct logent g_log[64]; volatile uint32_t g_nlog;
bc_t g_core;
static void rec(uint32_t k, uint32_t a, uint32_t b, const uint8_t *ad) {
    struct logent *e = &g_log[g_nlog++ & 63]; e->kind = k; e->a = a; e->b = b;
    if (ad) memcpy(e->ad, ad, BC_AD_LEN);
}
void hal_adv_burst_start(const uint8_t *ad, uint8_t len, uint16_t ms, bool conn) { rec(1, ms, conn, ad); }
void hal_adv_recovery_start(const uint8_t *ad, uint8_t len) { rec(2, len, 0, ad); }
void hal_adv_update(const uint8_t *ad, uint8_t len) { rec(3, len, 0, ad); }
void hal_adv_stop(void) { rec(4, 0, 0, 0); }
void hal_timer_arm(uint8_t id, uint32_t ms) { rec(5, id, ms, 0); }
void hal_timer_cancel(uint8_t id) { rec(6, id, 0, 0); }
void hal_enter_failsafe(void) { rec(7, 0, 0, 0); }
void hal_disconnect(void) { rec(8, 0, 0, 0); }
void hal_bootlog_clear(void) { rec(9, 0, 0, 0); }
void hal_idle(void) { rec(10, 0, 0, 0); }
/* entry points the test driver calls */
void t_init(const uint8_t *key, uint8_t boot) { g_nlog = 0; bc_init(&g_core, key, boot); }
void t_ready(void) { bc_on_stack_ready(&g_core); }
void t_edge(int pressed) { bc_on_edge(&g_core, pressed != 0); }
void t_timer(int id) { bc_on_timer(&g_core, (uint8_t)id); }
void t_stopped(void) { bc_on_adv_stopped(&g_core); }
void t_failed(void) { bc_on_adv_failed(&g_core); }
void t_conn(void) { bc_on_connect(&g_core); }
void t_disc(void) { bc_on_disconnect(&g_core); }
void t_idle(void) { bc_idle_work(&g_core); }
void t_cp(int op, int len) { uint8_t b = (uint8_t)op; bc_control_point(&g_core, &b, (uint16_t)len); }
void t_clearlog(void) { g_nlog = 0; }
