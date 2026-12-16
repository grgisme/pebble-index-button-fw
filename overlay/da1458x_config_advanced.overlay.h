/* Overlay appended to the SDK's da1458x_config_advanced.h by tools/fetch-sdk-files.py.
 * Only the settings this firmware needs; everything else keeps the SDK default. */
#undef CFG_TRNG
#define CFG_TRNG (32)                      /* boot nonce and seeds come from the TRNG */
#undef CFG_USE_CHACHA20_RAND               /* no security, no ChaCha20 */
#undef DB_HEAP_SZ
#define DB_HEAP_SZ 2048
#undef CFG_NVDS_TAG_BLE_CA_TIMER_DUR
#define CFG_NVDS_TAG_BLE_CA_TIMER_DUR 2000
#undef CFG_NVDS_TAG_BLE_CRA_TIMER_DUR
#define CFG_NVDS_TAG_BLE_CRA_TIMER_DUR 6
#undef CFG_NVDS_TAG_BLE_CA_MIN_RSSI
#define CFG_NVDS_TAG_BLE_CA_MIN_RSSI 0x40
#undef CFG_NVDS_TAG_BLE_CA_NB_PKT
#define CFG_NVDS_TAG_BLE_CA_NB_PKT 100
#undef CFG_NVDS_TAG_BLE_CA_NB_BAD_PKT
#define CFG_NVDS_TAG_BLE_CA_NB_BAD_PKT 50
#undef CFG_LOG_HEAP_USAGE
#undef CFG_BLE_METRICS
#undef CFG_PRODUCTION_DEBUG_OUTPUT
#undef CFG_LLM_RESOLVING_LIST_MAX
#define CFG_LLM_RESOLVING_LIST_MAX LLM_RESOLVING_LIST_MAX
/* GCC/GNU-ld build: no Keil scatter file tells the SDK what to retain. Without all three,
 * arch_turn_peripherals_off() powers RAM1 and RAM2 down in extended sleep and the wake
 * locks up (vectors and code sit in dead RAM). */
#define CFG_RETAIN_RAM_1_BLOCK
#define CFG_RETAIN_RAM_2_BLOCK
#define CFG_RETAIN_RAM_3_BLOCK
#undef CFG_AUTO_DETECT_NON_RET_HEAP
