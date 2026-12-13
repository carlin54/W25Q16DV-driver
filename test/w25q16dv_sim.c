/**
 * @file w25q16dv_sim.c
 * @brief Behavioural W25Q16DV model for host tests. See w25q16dv_sim.h.
 */

#include "w25q16dv_sim.h"

#include <string.h>

#define SR2_WRITABLE (W25Q16DV_SR2_SRP1 | W25Q16DV_SR2_QE | W25Q16DV_SR2_CMP)
#define SR2_OTP      (W25Q16DV_SR2_LB1 | W25Q16DV_SR2_LB2 | W25Q16DV_SR2_LB3)

void sim_clear_log(w25q16dv_sim_t *sim)
{
    sim->log_len = 0U;
    sim->transfers = 0U;
    sim->cs_errors = 0U;
    sim->total_delay_us = 0U;
}

void sim_power_on(w25q16dv_sim_t *sim)
{
    memset(sim, 0, sizeof *sim);
    memset(sim->mem, 0xFF, sizeof sim->mem);
    memset(sim->security, 0xFF, sizeof sim->security);
    memset(sim->sfdp, 0xFF, sizeof sim->sfdp);
    memcpy(sim->sfdp, "SFDP", 4U); /* JESD216 signature at offset 0. */
    sim->jedec[0] = W25Q16DV_JEDEC_MANUFACTURER;
    sim->jedec[1] = W25Q16DV_JEDEC_MEMORY_TYPE;
    sim->jedec[2] = W25Q16DV_JEDEC_CAPACITY;
    sim->unique_id = 0x0123456789ABCDEFULL;
    sim->op_polls = 3U;
}

int sim_find_frame(const w25q16dv_sim_t *sim, uint8_t opcode)
{
    size_t i;
    for (i = 0U; i < sim->log_len; i++) {
        if ((sim->log[i].len > 0U) && (sim->log[i].head[0] == opcode)) {
            return (int)i;
        }
    }
    return -1;
}

/* ------------------------------------------------------------------------- */

static void start_busy(w25q16dv_sim_t *sim, sim_op_t op)
{
    sim->sr1 |= W25Q16DV_SR1_BUSY;
    sim->op = op;
    sim->busy_polls = sim->op_polls;
}

static void finish_busy(w25q16dv_sim_t *sim)
{
    sim->sr1 &= (uint8_t)~(W25Q16DV_SR1_BUSY | W25Q16DV_SR1_WEL);
    sim->op = SIM_OP_NONE;
    sim->busy_polls = 0U;
}

static uint8_t read_sr1(w25q16dv_sim_t *sim)
{
    uint8_t value = sim->sr1;

    if (((sim->sr1 & W25Q16DV_SR1_BUSY) != 0U) && !sim->stuck_busy) {
        if (sim->busy_polls > 0U) {
            sim->busy_polls--;
        }
        if (sim->busy_polls == 0U) {
            finish_busy(sim);
        }
    }
    return value;
}

static bool security_locked(const w25q16dv_sim_t *sim, unsigned reg)
{
    static const uint8_t lock_bit[3] = {W25Q16DV_SR2_LB1, W25Q16DV_SR2_LB2, W25Q16DV_SR2_LB3};
    return (sim->sr2 & lock_bit[reg - 1U]) != 0U;
}

/** Clock one byte while /CS is low; returns the byte the chip drives on DO. */
static uint8_t clock_byte(w25q16dv_sim_t *sim, uint8_t in)
{
    size_t i = sim->pos++;

    if (i == 0U) {
        sim->opcode = in;
        sim->addr = 0U;
        sim->data_count = 0U;
        return 0xFFU;
    }
    if (sim->powered_down && (sim->opcode != 0xABU)) {
        return 0xFFU; /* DO is high-Z in power-down. */
    }

    /* Collect the 24-bit address for instructions that have one. */
    switch (sim->opcode) {
    case 0x90U: case 0x5AU: case 0x03U: case 0x0BU: case 0x48U:
    case 0x02U: case 0x42U: case 0x20U: case 0x52U: case 0xD8U: case 0x44U:
        if (i <= 3U) {
            sim->addr = (sim->addr << 8) | in;
            return 0xFFU;
        }
        break;
    default:
        break;
    }

    switch (sim->opcode) {
    case 0x05U:
        return read_sr1(sim);
    case 0x35U:
        return sim->sr2;
    case 0x9FU:
        return (i <= 3U) ? sim->jedec[i - 1U] : 0xFFU;
    case 0x90U:
        return (((i - 4U) % 2U) == 0U) ? W25Q16DV_JEDEC_MANUFACTURER : W25Q16DV_DEVICE_ID;
    case 0xABU:
        return (i <= 3U) ? 0xFFU : W25Q16DV_DEVICE_ID;
    case 0x4BU:
        if ((i <= 4U) || (i > 12U)) {
            return 0xFFU;
        }
        return (uint8_t)(sim->unique_id >> (56U - 8U * (unsigned)(i - 5U)));
    case 0x5AU:
        return (i == 4U) ? 0xFFU : sim->sfdp[(sim->addr + (i - 5U)) & 0xFFU];
    case 0x03U:
        return sim->mem[(sim->addr + (i - 4U)) % W25Q16DV_CAPACITY_BYTES];
    case 0x0BU:
        if (i == 4U) {
            return 0xFFU;
        }
        return sim->mem[(sim->addr + (i - 5U)) % W25Q16DV_CAPACITY_BYTES];
    case 0x48U: {
        unsigned reg = (unsigned)((sim->addr >> 12) & 0x3U);
        if ((i == 4U) || (reg == 0U)) {
            return 0xFFU;
        }
        return sim->security[reg - 1U][(sim->addr + (i - 5U)) & 0xFFU];
    }
    case 0x02U:
    case 0x42U: {
        /* Data past the end of the page wraps to its start (7.2.21). */
        size_t k = ((sim->addr & 0xFFU) + sim->data_count) & 0xFFU;
        sim->page_buf[k] = in;
        sim->page_written[k] = true;
        sim->data_count++;
        return 0xFFU;
    }
    case 0x01U:
        if (i <= 2U) {
            sim->wsr[i - 1U] = in;
        }
        sim->data_count = i;
        return 0xFFU;
    default:
        return 0xFFU;
    }
}

static void commit_program(w25q16dv_sim_t *sim, uint8_t *page)
{
    size_t k;
    for (k = 0U; k < 256U; k++) {
        if (sim->page_written[k]) {
            page[k] &= sim->page_buf[k]; /* Programming only clears bits. */
        }
    }
}

static void do_write_status(w25q16dv_sim_t *sim)
{
    uint8_t new_sr2;

    /* /CS must rise after exactly 8 or 16 data bits (7.2.9). */
    if ((sim->data_count != 1U) && (sim->data_count != 2U)) {
        return;
    }
    if (sim->data_count == 2U) {
        new_sr2 = sim->wsr[1];
    } else {
        /* 25X-compatible 8-bit form clears CMP and QE. */
        new_sr2 = (uint8_t)(sim->sr2 & ~(W25Q16DV_SR2_CMP | W25Q16DV_SR2_QE));
    }
    sim->sr1 = (uint8_t)((sim->sr1 & 0x03U) | (sim->wsr[0] & 0xFCU));
    sim->sr2 = (uint8_t)((sim->sr2 & (W25Q16DV_SR2_SUS | SR2_OTP)) | (new_sr2 & SR2_WRITABLE) |
                         (new_sr2 & SR2_OTP));

    if ((sim->sr1 & W25Q16DV_SR1_WEL) != 0U) {
        start_busy(sim, SIM_OP_STATUS); /* Non-volatile write takes tW. */
    }
}

/** /CS rising edge: execute the instruction that was just shifted in. */
static void end_frame(w25q16dv_sim_t *sim)
{
    uint8_t op = sim->opcode;
    bool wel = (sim->sr1 & W25Q16DV_SR1_WEL) != 0U;
    bool suspended = (sim->sr2 & W25Q16DV_SR2_SUS) != 0U;
    uint32_t size = 0U;

    if (sim->pos == 0U) {
        return;
    }
    if (sim->powered_down) {
        if (op == 0xABU) {
            sim->powered_down = false;
        }
        return;
    }

    /* Enable Reset must be immediately followed by Reset (7.2.40). Reset
     * is accepted even while BUSY and aborts the operation. */
    if (op == 0x66U) {
        sim->reset_enabled = true;
        return;
    }
    if (op == 0x99U) {
        if (sim->reset_enabled) {
            finish_busy(sim);
            sim->sr2 &= (uint8_t)~W25Q16DV_SR2_SUS;
            sim->volatile_we = false;
            sim->saved_busy_polls = 0U;
        }
        sim->reset_enabled = false;
        return;
    }
    sim->reset_enabled = false;

    /* While BUSY only status reads and suspend are accepted (7.1.1). */
    if (((sim->sr1 & W25Q16DV_SR1_BUSY) != 0U) && (op != 0x05U) && (op != 0x35U) &&
        (op != 0x75U)) {
        return;
    }

    switch (op) {
    case 0x06U:
        sim->sr1 |= W25Q16DV_SR1_WEL;
        break;
    case 0x04U:
        sim->sr1 &= (uint8_t)~W25Q16DV_SR1_WEL;
        break;
    case 0x50U:
        sim->volatile_we = true;
        return; /* Keep volatile_we for the following 01h. */
    case 0x01U:
        if ((wel || sim->volatile_we) && !suspended) {
            do_write_status(sim);
        }
        break;
    case 0x02U:
        if (wel && (sim->data_count > 0U)) {
            commit_program(sim, &sim->mem[sim->addr & ~0xFFUL]);
            start_busy(sim, SIM_OP_PROGRAM);
        }
        break;
    case 0x20U:
        size = W25Q16DV_SECTOR_SIZE;
        break;
    case 0x52U:
        size = W25Q16DV_BLOCK32_SIZE;
        break;
    case 0xD8U:
        size = W25Q16DV_BLOCK64_SIZE;
        break;
    case 0xC7U:
    case 0x60U:
        if (wel && !suspended) {
            memset(sim->mem, 0xFF, sizeof sim->mem);
            start_busy(sim, SIM_OP_CHIP_ERASE);
        }
        break;
    case 0x44U:
    case 0x42U: {
        unsigned reg = (unsigned)((sim->addr >> 12) & 0x3U);
        if (wel && (reg != 0U) && !security_locked(sim, reg)) {
            if (op == 0x44U) {
                memset(sim->security[reg - 1U], 0xFF, W25Q16DV_SECURITY_REG_SIZE);
                start_busy(sim, SIM_OP_ERASE);
            } else if (sim->data_count > 0U) {
                commit_program(sim, sim->security[reg - 1U]);
                start_busy(sim, SIM_OP_PROGRAM);
            }
        }
        break;
    }
    case 0x75U:
        /* Ignored unless BUSY=1, SUS=0 and the op is suspendable (7.2.27). */
        if (((sim->sr1 & W25Q16DV_SR1_BUSY) != 0U) && !suspended &&
            ((sim->op == SIM_OP_PROGRAM) || (sim->op == SIM_OP_ERASE))) {
            sim->saved_busy_polls = sim->busy_polls;
            sim->sr1 &= (uint8_t)~W25Q16DV_SR1_BUSY;
            sim->sr2 |= W25Q16DV_SR2_SUS;
        }
        break;
    case 0x7AU:
        if (suspended) {
            sim->sr2 &= (uint8_t)~W25Q16DV_SR2_SUS;
            sim->sr1 |= W25Q16DV_SR1_BUSY;
            sim->busy_polls = sim->saved_busy_polls;
        }
        break;
    case 0xB9U:
        sim->powered_down = true;
        break;
    default:
        break;
    }

    if ((size != 0U) && wel && !suspended) {
        memset(&sim->mem[sim->addr & ~(size - 1U)], 0xFF, size);
        start_busy(sim, SIM_OP_ERASE);
    }
    if (op != 0x50U) {
        sim->volatile_we = false;
    }
    memset(sim->page_written, 0, sizeof sim->page_written);
}

/* ------------------------------------------------------------------------- */
/* HAL hooks                                                                  */
/* ------------------------------------------------------------------------- */

static int hal_transfer(void *user, const uint8_t *tx, uint8_t *rx, size_t len)
{
    w25q16dv_sim_t *sim = user;
    size_t i;

    sim->transfers++;
    if ((sim->fail_transfer_n != 0U) && (sim->transfers == sim->fail_transfer_n)) {
        return -1;
    }
    if (!sim->cs_low) {
        sim->cs_errors++;
    }

    for (i = 0U; i < len; i++) {
        uint8_t in = (tx != NULL) ? tx[i] : 0x00U;
        uint8_t out;

        if ((sim->log_len > 0U) && sim->cs_low) {
            sim_frame_t *frame = &sim->log[sim->log_len - 1U];
            if (frame->len < SIM_LOG_FRAME_HEAD) {
                frame->head[frame->len] = in;
            }
            frame->len++;
        }

        out = sim->disconnected ? 0x00U : clock_byte(sim, in);
        if (rx != NULL) {
            rx[i] = out;
        }
    }
    return 0;
}

static void hal_chip_select(void *user, bool selected)
{
    w25q16dv_sim_t *sim = user;

    if (selected) {
        if (sim->cs_low) {
            sim->cs_errors++;
        }
        sim->cs_low = true;
        sim->pos = 0U;
        if (sim->log_len < SIM_LOG_MAX) {
            memset(&sim->log[sim->log_len], 0, sizeof sim->log[0]);
            sim->log_len++;
        }
    } else {
        if (sim->cs_low && !sim->disconnected) {
            end_frame(sim);
        }
        sim->cs_low = false;
    }
}

static void hal_delay_us(void *user, uint32_t us)
{
    w25q16dv_sim_t *sim = user;
    sim->total_delay_us += us;
}

w25q16dv_hal_t sim_hal(w25q16dv_sim_t *sim)
{
    w25q16dv_hal_t hal;
    hal.transfer = hal_transfer;
    hal.chip_select = hal_chip_select;
    hal.delay_us = hal_delay_us;
    hal.user = sim;
    return hal;
}
