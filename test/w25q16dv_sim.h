/**
 * @file w25q16dv_sim.h
 * @brief Behavioural model of a W25Q16DV used as the SPI back end in host tests.
 *
 * The simulator decodes the byte stream exactly as the chip would: opcodes,
 * 24-bit addresses, dummy bytes, the write enable latch, BUSY, page wrap,
 * program-only-clears-bits semantics, suspend/resume, power-down and the
 * software reset sequence. Commands take effect when /CS goes high, as on the
 * real part. It also records every SPI frame and counts protocol violations,
 * and can inject faults (failed transfers, a chip stuck busy, a dead bus).
 *
 * Not modelled: block protection (BP/TB/SEC/CMP), dual/quad I/O, burst wrap.
 */

#ifndef W25Q16DV_SIM_H
#define W25Q16DV_SIM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "w25q16dv.h"

#define SIM_LOG_MAX        512U
#define SIM_LOG_FRAME_HEAD 8U

/** One /CS-low period as seen on the bus. */
typedef struct {
    uint8_t head[SIM_LOG_FRAME_HEAD]; /**< First bytes sent (opcode, address...). */
    size_t len;                       /**< Total bytes clocked in the frame. */
} sim_frame_t;

typedef enum { SIM_OP_NONE, SIM_OP_PROGRAM, SIM_OP_ERASE, SIM_OP_CHIP_ERASE, SIM_OP_STATUS } sim_op_t;

typedef struct {
    /* Device contents. */
    uint8_t mem[W25Q16DV_CAPACITY_BYTES];
    uint8_t security[W25Q16DV_SECURITY_REG_COUNT][W25Q16DV_SECURITY_REG_SIZE];
    uint8_t sfdp[256];
    uint8_t jedec[3];
    uint64_t unique_id;

    /* Device state. */
    uint8_t sr1;
    uint8_t sr2;
    bool powered_down;
    bool reset_enabled;
    bool volatile_we;
    sim_op_t op;               /**< Operation in progress or suspended. */
    unsigned busy_polls;       /**< SR1 reads left before the current op finishes. */
    unsigned saved_busy_polls; /**< Remaining polls of a suspended op. */

    /* Configuration and fault injection. */
    unsigned op_polls;        /**< SR1 reads an operation stays busy for (default 3). */
    bool stuck_busy;          /**< BUSY never clears once set. */
    bool disconnected;        /**< Chip absent: ignores commands, MISO reads 0x00. */
    unsigned fail_transfer_n; /**< Make the n-th transfer call fail (1-based, 0 = never). */

    /* Bus decoder for the frame in progress. */
    bool cs_low;
    size_t pos;
    uint8_t opcode;
    uint32_t addr;
    size_t data_count;
    uint8_t page_buf[256];
    bool page_written[256];
    uint8_t wsr[2];

    /* Instrumentation. */
    sim_frame_t log[SIM_LOG_MAX];
    size_t log_len;
    unsigned transfers;
    unsigned cs_errors;       /**< Nested selects, or transfers with /CS high. */
    uint64_t total_delay_us;
} w25q16dv_sim_t;

/** Reset the model to its power-on state: array, security registers erased. */
void sim_power_on(w25q16dv_sim_t *sim);

/** Clear the frame log and counters without touching device state. */
void sim_clear_log(w25q16dv_sim_t *sim);

/** HAL that routes the driver's SPI traffic into @p sim. */
w25q16dv_hal_t sim_hal(w25q16dv_sim_t *sim);

/** Index of the first logged frame whose opcode is @p opcode, or -1. */
int sim_find_frame(const w25q16dv_sim_t *sim, uint8_t opcode);

#endif /* W25Q16DV_SIM_H */
