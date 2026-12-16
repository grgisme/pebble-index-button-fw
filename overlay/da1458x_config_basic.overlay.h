/* Overlay appended to the SDK's da1458x_config_basic.h by tools/fetch-sdk-files.py.
 * Only the settings this firmware needs; everything else keeps the SDK default.
 * The SDK defines CFG_DEVELOPMENT_DEBUG for its examples. It must be OFF on a ring:
 * with it on, a HardFault or watchdog NMI spins with the watchdog frozen and only SWD
 * gets the ring back. With it off, the NMI handler in src/interrupts.c enters failsafe. */
#undef CFG_DEVELOPMENT_DEBUG
#undef CFG_APP_SECURITY            /* no pairing or bonding */
#undef CFG_PRINTF
#undef CFG_UART1_SDK
#undef CFG_SPI_FLASH_ENABLE        /* the app drives the SPI flash itself (user_app.c) */
#undef CFG_I2C_EEPROM_ENABLE
#undef CFG_UART_DMA_SUPPORT
#undef CFG_SPI_DMA_SUPPORT
#undef CFG_I2C_DMA_SUPPORT
#undef CFG_ADC_DMA_SUPPORT
#undef CFG_POWER_MODE_BYPASS
#undef CFG_MAX_CONNECTIONS
#define CFG_MAX_CONNECTIONS (1)
