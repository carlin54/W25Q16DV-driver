/**
 * @file w25q16dv_port_tirtos.c
 * @brief W25Q16DV HAL for TI-RTOS / SimpleLink TI Drivers.
 */

#include "w25q16dv_port_tirtos.h"

#include <stddef.h>
#include <string.h>
#include <unistd.h>

#include <ti/drivers/GPIO.h>
#include <ti/drivers/SPI.h>

/* Some TI SPI implementations (DMA-backed ones in particular) cap the size of
 * a single transaction. Longer transfers are split; /CS stays low throughout,
 * so the chip sees one continuous frame. */
#ifndef W25Q16DV_TIRTOS_MAX_CHUNK
#define W25Q16DV_TIRTOS_MAX_CHUNK 1024U
#endif

static int tirtos_transfer(void *user, const uint8_t *tx, uint8_t *rx, size_t len)
{
    w25q16dv_tirtos_t *port = user;

    while (len > 0U) {
        SPI_Transaction t;
        size_t chunk = (len < W25Q16DV_TIRTOS_MAX_CHUNK) ? len : W25Q16DV_TIRTOS_MAX_CHUNK;

        memset(&t, 0, sizeof t);
        t.count = chunk;
        /* TI's txBuf is non-const but is only read. NULL makes the driver
         * clock out its default TX value, which the flash ignores. */
        t.txBuf = (void *)(uintptr_t)tx;
        t.rxBuf = rx;

        if (!SPI_transfer(port->spi, &t)) {
            return -1;
        }
        if (tx != NULL) {
            tx += chunk;
        }
        if (rx != NULL) {
            rx += chunk;
        }
        len -= chunk;
    }
    return 0;
}

static void tirtos_chip_select(void *user, bool selected)
{
    w25q16dv_tirtos_t *port = user;
    GPIO_write(port->cs_gpio, selected ? 0U : 1U);
}

static void tirtos_delay_us(void *user, uint32_t us)
{
    (void)user;
    /* The driver only asks for short delays (<= W25Q16DV_POLL_INTERVAL_US),
     * well inside the 1 s limit of TI's POSIX usleep(). Sleeping rather than
     * spinning lets other tasks run during long erases. */
    usleep(us);
}

bool w25q16dv_tirtos_open(w25q16dv_tirtos_t *port, uint_least8_t spi_index,
                          uint_least8_t cs_gpio, uint32_t bit_rate, w25q16dv_hal_t *hal)
{
    SPI_Params params;

    if ((port == NULL) || (hal == NULL)) {
        return false;
    }

    /* Configure /CS as an output that starts HIGH (deselected). */
    port->cs_gpio = cs_gpio;
    GPIO_setConfig(cs_gpio, GPIO_CFG_OUTPUT | GPIO_CFG_OUT_HIGH);

    SPI_Params_init(&params);
    params.mode = SPI_MASTER;
    params.frameFormat = SPI_POL0_PHA0; /* SPI mode 0 */
    params.dataSize = 8U;
    params.bitRate = bit_rate;
    params.transferMode = SPI_MODE_BLOCKING;

    port->spi = SPI_open(spi_index, &params);
    if (port->spi == NULL) {
        return false;
    }

    hal->transfer = tirtos_transfer;
    hal->chip_select = tirtos_chip_select;
    hal->delay_us = tirtos_delay_us;
    hal->user = port;
    return true;
}

void w25q16dv_tirtos_close(w25q16dv_tirtos_t *port)
{
    if ((port != NULL) && (port->spi != NULL)) {
        SPI_close(port->spi);
        port->spi = NULL;
    }
}
