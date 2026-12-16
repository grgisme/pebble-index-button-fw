/* Hung-state loops for the Cortex-M0+ Unicorn run (hang_m0.py). Each body is what a wedged image would be doing.
 * WATCHDOG_REG is where the SDK's wdg_reload() writes (da14531.h: 0x50003100); only main-loop-style code writes it here,
 * exactly like arch_main.c. Built with the same -mcpu=cortex-m0plus -mthumb as the firmware. */
#include <stdint.h>
#define WATCHDOG_REG   (*(volatile uint16_t *)0x50003100)
#define RADIO_BUSY     (*(volatile uint32_t *)0x50000F00)   /* never changes: a radio poll that never completes */
#define BLE_WAKE_STAT  (*(volatile uint32_t *)0x50000F04)   /* never changes: BLE wake that never returns */
#define WDG_DEFAULT    0xC8

void h_healthy(void)  { for (int i = 0; i < 20; i++) { for (volatile int k = 0; k < 1000; k++) { } WATCHDOG_REG = WDG_DEFAULT; } }
void h_loop(void)     { WATCHDOG_REG = WDG_DEFAULT; for (;;) { __asm volatile("nop"); } }
void h_masked(void)   { WATCHDOG_REG = WDG_DEFAULT; __asm volatile("cpsid i"); for (;;) { __asm volatile("nop"); } }
void h_burst(void)    { WATCHDOG_REG = WDG_DEFAULT; while (RADIO_BUSY == 0) { } }                       /* IRQs enabled, nothing arrives */
void h_blewake(void)  { WATCHDOG_REG = WDG_DEFAULT; __asm volatile("cpsid i"); while (BLE_WAKE_STAT == 0) { } }  /* the wake IRQ is masked out */
