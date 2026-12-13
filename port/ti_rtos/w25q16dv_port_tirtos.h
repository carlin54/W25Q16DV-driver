/**
 * @file w25q16dv_port_tirtos.h
 * @brief W25Q16DV HAL for TI-RTOS / SimpleLink TI Drivers (SPI + GPIO + POSIX).
 *
 * This is the platform the driver was originally written for (an MSP432
 * board). It is not compiled in CI because it needs the TI SDK headers.
 *
 * Usage:
 * @code
 *   static w25q16dv_tirtos_t port;
 *   static w25q16dv_t flash;
 *   w25q16dv_hal_t hal;
 *
 *   SPI_init();
 *   GPIO_init();
 *   if (!w25q16dv_tirtos_open(&port, Board_SPI_MASTER, Board_SPI_MASTER_READY,
 *                             10000000U, &hal)) {
 *       // SPI instance could not be opened
 *   }
 *   w25q16dv_status_t st = w25q16dv_init(&flash, &hal);
 * @endcode
 */

#ifndef W25Q16DV_PORT_TIRTOS_H
#define W25Q16DV_PORT_TIRTOS_H

#include <stdbool.h>
#include <stdint.h>

#include <ti/drivers/SPI.h>

#include "w25q16dv.h"

#ifdef __cplusplus
extern "C" {
#endif

/** State for one chip on a TI SPI instance with a GPIO-driven /CS. */
typedef struct {
    SPI_Handle spi;        /**< Handle from SPI_open(). */
    uint_least8_t cs_gpio; /**< GPIO index wired to the chip's /CS pin. */
} w25q16dv_tirtos_t;

/**
 * @brief Open the SPI instance, configure /CS (idle high) and build a HAL.
 *
 * Call SPI_init() and GPIO_init() first.
 *
 * @param port      Port state; must outlive the driver instance.
 * @param spi_index Board SPI index, e.g. Board_SPI_MASTER / CONFIG_SPI_0.
 * @param cs_gpio   Board GPIO index wired to /CS.
 * @param bit_rate  SCK frequency in Hz. Keep it at or below 50 MHz if you use
 *                  w25q16dv_read() (03h); Fast Read allows up to 104 MHz.
 * @param[out] hal  Filled in, ready to pass to w25q16dv_init().
 * @return false if SPI_open() failed.
 */
bool w25q16dv_tirtos_open(w25q16dv_tirtos_t *port, uint_least8_t spi_index,
                          uint_least8_t cs_gpio, uint32_t bit_rate, w25q16dv_hal_t *hal);

/** @brief Close the SPI instance opened by w25q16dv_tirtos_open(). */
void w25q16dv_tirtos_close(w25q16dv_tirtos_t *port);

#ifdef __cplusplus
}
#endif

#endif /* W25Q16DV_PORT_TIRTOS_H */
