/**
 * @file host_demo.c
 * @brief End-to-end example of the driver API, runnable on a PC.
 *
 * The HAL here routes SPI traffic into the simulated chip from the test
 * suite, so this runs anywhere. On real hardware, swap sim_hal() for your
 * platform's HAL (see port/ti_rtos/ for an example); nothing else changes.
 */

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "w25q16dv.h"
#include "w25q16dv_sim.h"

#define TRY(expr)                                                                  \
    do {                                                                           \
        w25q16dv_status_t st_ = (expr);                                            \
        if (st_ != W25Q16DV_OK) {                                                  \
            fprintf(stderr, "%s failed: %s\n", #expr, w25q16dv_status_str(st_));   \
            return 1;                                                              \
        }                                                                          \
    } while (0)

static w25q16dv_sim_t chip;

int main(void)
{
    w25q16dv_t flash;
    w25q16dv_hal_t hal;
    w25q16dv_jedec_id_t id;
    uint64_t uid;
    const char message[] = "Hello from the W25Q16DV driver!";
    char readback[sizeof message];

    sim_power_on(&chip);
    hal = sim_hal(&chip);

    /* 1. Bind the driver to the bus and verify the chip. */
    TRY(w25q16dv_init(&flash, &hal));
    TRY(w25q16dv_read_jedec_id(&flash, &id));
    TRY(w25q16dv_read_unique_id(&flash, &uid));
    printf("JEDEC ID %02X %02X %02X, unique ID %016" PRIX64 "\n", id.manufacturer,
           id.memory_type, id.capacity, uid);

    /* 2. Erase a 4 KiB sector, then write and read back a string. */
    TRY(w25q16dv_erase(&flash, W25Q16DV_ERASE_SECTOR_4K, 0x010000U));
    TRY(w25q16dv_write(&flash, 0x010000U, (const uint8_t *)message, sizeof message));
    TRY(w25q16dv_fast_read(&flash, 0x010000U, (uint8_t *)readback, sizeof readback));
    printf("Read back: \"%s\"\n", readback);

    /* 3. Put the chip to sleep when done. */
    TRY(w25q16dv_deinit(&flash));
    printf("%s\n", (memcmp(message, readback, sizeof message) == 0) ? "OK" : "MISMATCH");
    return 0;
}
