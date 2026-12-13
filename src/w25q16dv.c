/**
 * @file w25q16dv.c
 * @brief Winbond W25Q16DV SPI NOR flash driver implementation.
 *
 * Section numbers in comments refer to the W25Q16DV datasheet, Revision I.
 *
 * @copyright Copyright (c) 2019-2026 Carlin R Connell. MIT License.
 */

#include "w25q16dv.h"

/* 7.2.2 - 7.2.4 Instruction set tables (only the single-I/O subset is used). */
#define CMD_WRITE_ENABLE            0x06U
#define CMD_WRITE_ENABLE_VOLATILE   0x50U
#define CMD_WRITE_DISABLE           0x04U
#define CMD_READ_STATUS_1           0x05U
#define CMD_READ_STATUS_2           0x35U
#define CMD_WRITE_STATUS            0x01U
#define CMD_PAGE_PROGRAM            0x02U
#define CMD_SECTOR_ERASE_4K         0x20U
#define CMD_BLOCK_ERASE_32K         0x52U
#define CMD_BLOCK_ERASE_64K         0xD8U
#define CMD_CHIP_ERASE              0xC7U
#define CMD_SUSPEND                 0x75U
#define CMD_RESUME                  0x7AU
#define CMD_POWER_DOWN              0xB9U
#define CMD_RELEASE_POWER_DOWN      0xABU
#define CMD_READ_DATA               0x03U
#define CMD_FAST_READ               0x0BU
#define CMD_MANUFACTURER_DEVICE_ID  0x90U
#define CMD_JEDEC_ID                0x9FU
#define CMD_UNIQUE_ID               0x4BU
#define CMD_READ_SFDP               0x5AU
#define CMD_SECURITY_ERASE          0x44U
#define CMD_SECURITY_PROGRAM        0x42U
#define CMD_SECURITY_READ           0x48U
#define CMD_ENABLE_RESET            0x66U
#define CMD_RESET                   0x99U

#define DUMMY_BYTE                  0x00U
#define SFDP_SIZE                   256U

/* ------------------------------------------------------------------------- */
/* Low-level helpers                                                          */
/* ------------------------------------------------------------------------- */

static bool dev_ready(const w25q16dv_t *dev)
{
    return (dev != NULL) && dev->initialized;
}

static void put_addr(uint8_t *dst, uint32_t addr)
{
    dst[0] = (uint8_t)(addr >> 16);
    dst[1] = (uint8_t)(addr >> 8);
    dst[2] = (uint8_t)addr;
}

/**
 * One complete SPI transaction: select, send the instruction header, clock
 * the optional data phase, deselect. /CS is always released, even on error.
 */
static w25q16dv_status_t transact(w25q16dv_t *dev, const uint8_t *hdr, size_t hdr_len,
                                  const uint8_t *tx, uint8_t *rx, size_t len)
{
    const w25q16dv_hal_t *hal = &dev->hal;
    int err;

    hal->chip_select(hal->user, true);
    err = hal->transfer(hal->user, hdr, NULL, hdr_len);
    if ((err == 0) && (len > 0U)) {
        err = hal->transfer(hal->user, tx, rx, len);
    }
    hal->chip_select(hal->user, false);

    return (err == 0) ? W25Q16DV_OK : W25Q16DV_ERR_SPI;
}

static w25q16dv_status_t command(w25q16dv_t *dev, uint8_t opcode)
{
    return transact(dev, &opcode, 1U, NULL, NULL, 0U);
}

static w25q16dv_status_t read_register(w25q16dv_t *dev, uint8_t opcode, uint8_t *value)
{
    return transact(dev, &opcode, 1U, NULL, value, 1U);
}

static w25q16dv_status_t wait_ready(w25q16dv_t *dev, uint32_t timeout_us)
{
    uint32_t waited = 0U;

    for (;;) {
        uint8_t sr1 = 0U;
        w25q16dv_status_t st = read_register(dev, CMD_READ_STATUS_1, &sr1);
        if (st != W25Q16DV_OK) {
            return st;
        }
        if ((sr1 & W25Q16DV_SR1_BUSY) == 0U) {
            return W25Q16DV_OK;
        }
        if (waited >= timeout_us) {
            return W25Q16DV_ERR_TIMEOUT;
        }
        dev->hal.delay_us(dev->hal.user, W25Q16DV_POLL_INTERVAL_US);
        waited += W25Q16DV_POLL_INTERVAL_US;
    }
}

/**
 * Write Enable, then confirm WEL actually latched (7.2.5). The chip ignores
 * 06h while BUSY, so that case is reported as a state error rather than as a
 * write-enable failure.
 */
static w25q16dv_status_t write_enable_checked(w25q16dv_t *dev)
{
    uint8_t sr1 = 0U;
    w25q16dv_status_t st = command(dev, CMD_WRITE_ENABLE);

    if (st == W25Q16DV_OK) {
        st = read_register(dev, CMD_READ_STATUS_1, &sr1);
    }
    if (st != W25Q16DV_OK) {
        return st;
    }
    if ((sr1 & W25Q16DV_SR1_BUSY) != 0U) {
        return W25Q16DV_ERR_STATE;
    }
    if ((sr1 & W25Q16DV_SR1_WEL) == 0U) {
        return W25Q16DV_ERR_WRITE_ENABLE;
    }
    return W25Q16DV_OK;
}

static bool range_ok(uint32_t addr, size_t len, uint32_t limit)
{
    return (addr < limit) && (len <= (size_t)(limit - addr));
}

/* ------------------------------------------------------------------------- */
/* Lifecycle                                                                  */
/* ------------------------------------------------------------------------- */

w25q16dv_status_t w25q16dv_init(w25q16dv_t *dev, const w25q16dv_hal_t *hal)
{
    w25q16dv_jedec_id_t id;
    uint8_t opcode = CMD_JEDEC_ID;
    uint8_t raw[3] = {0U, 0U, 0U};
    w25q16dv_status_t st;

    if ((dev == NULL) || (hal == NULL) || (hal->transfer == NULL) ||
        (hal->chip_select == NULL) || (hal->delay_us == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }

    dev->hal = *hal;
    dev->initialized = false;

    /* Make sure /CS starts released, then wake the chip in case a previous
     * run left it in deep power-down (it would ignore everything else). */
    dev->hal.chip_select(dev->hal.user, false);
    st = command(dev, CMD_RELEASE_POWER_DOWN);
    if (st != W25Q16DV_OK) {
        return st;
    }
    dev->hal.delay_us(dev->hal.user, W25Q16DV_DELAY_RELEASE_PD_US);

    st = transact(dev, &opcode, 1U, NULL, raw, sizeof raw);
    if (st != W25Q16DV_OK) {
        return st;
    }
    id.manufacturer = raw[0];
    id.memory_type = raw[1];
    id.capacity = raw[2];

    if ((id.manufacturer != W25Q16DV_JEDEC_MANUFACTURER) ||
        (id.memory_type != W25Q16DV_JEDEC_MEMORY_TYPE) ||
        (id.capacity != W25Q16DV_JEDEC_CAPACITY)) {
        return W25Q16DV_ERR_ID;
    }

    dev->initialized = true;
    return W25Q16DV_OK;
}

w25q16dv_status_t w25q16dv_deinit(w25q16dv_t *dev)
{
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = w25q16dv_power_down(dev);
    dev->initialized = false;
    return st;
}

/* ------------------------------------------------------------------------- */
/* Identification                                                             */
/* ------------------------------------------------------------------------- */

w25q16dv_status_t w25q16dv_read_jedec_id(w25q16dv_t *dev, w25q16dv_jedec_id_t *id)
{
    uint8_t opcode = CMD_JEDEC_ID;
    uint8_t raw[3] = {0U, 0U, 0U};
    w25q16dv_status_t st;

    if (!dev_ready(dev) || (id == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = transact(dev, &opcode, 1U, NULL, raw, sizeof raw);
    if (st == W25Q16DV_OK) {
        id->manufacturer = raw[0];
        id->memory_type = raw[1];
        id->capacity = raw[2];
    }
    return st;
}

w25q16dv_status_t w25q16dv_read_manufacturer_device_id(w25q16dv_t *dev,
                                                       uint8_t *manufacturer,
                                                       uint8_t *device_id)
{
    /* 7.2.31: instruction followed by address 000000h, then MF and ID bytes. */
    const uint8_t hdr[4] = {CMD_MANUFACTURER_DEVICE_ID, 0U, 0U, 0U};
    uint8_t raw[2] = {0U, 0U};
    w25q16dv_status_t st;

    if (!dev_ready(dev) || (manufacturer == NULL) || (device_id == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = transact(dev, hdr, sizeof hdr, NULL, raw, sizeof raw);
    if (st == W25Q16DV_OK) {
        *manufacturer = raw[0];
        *device_id = raw[1];
    }
    return st;
}

w25q16dv_status_t w25q16dv_read_unique_id(w25q16dv_t *dev, uint64_t *unique_id)
{
    /* 7.2.34: instruction followed by four dummy bytes, then ID63..ID0. */
    const uint8_t hdr[5] = {CMD_UNIQUE_ID, DUMMY_BYTE, DUMMY_BYTE, DUMMY_BYTE, DUMMY_BYTE};
    uint8_t raw[8];
    uint64_t value = 0U;
    size_t i;
    w25q16dv_status_t st;

    if (!dev_ready(dev) || (unique_id == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = transact(dev, hdr, sizeof hdr, NULL, raw, sizeof raw);
    if (st != W25Q16DV_OK) {
        return st;
    }
    for (i = 0U; i < sizeof raw; i++) {
        value = (value << 8) | raw[i];
    }
    *unique_id = value;
    return W25Q16DV_OK;
}

w25q16dv_status_t w25q16dv_read_sfdp(w25q16dv_t *dev, uint8_t addr, uint8_t *buf,
                                     size_t len)
{
    uint8_t hdr[5] = {CMD_READ_SFDP, 0U, 0U, 0U, DUMMY_BYTE};

    if (!dev_ready(dev) || ((buf == NULL) && (len > 0U)) ||
        !range_ok(addr, len, SFDP_SIZE)) {
        return W25Q16DV_ERR_PARAM;
    }
    if (len == 0U) {
        return W25Q16DV_OK;
    }
    put_addr(&hdr[1], addr);
    return transact(dev, hdr, sizeof hdr, NULL, buf, len);
}

/* ------------------------------------------------------------------------- */
/* Status registers                                                           */
/* ------------------------------------------------------------------------- */

w25q16dv_status_t w25q16dv_read_status1(w25q16dv_t *dev, uint8_t *sr1)
{
    if (!dev_ready(dev) || (sr1 == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }
    return read_register(dev, CMD_READ_STATUS_1, sr1);
}

w25q16dv_status_t w25q16dv_read_status2(w25q16dv_t *dev, uint8_t *sr2)
{
    if (!dev_ready(dev) || (sr2 == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }
    return read_register(dev, CMD_READ_STATUS_2, sr2);
}

w25q16dv_status_t w25q16dv_write_status(w25q16dv_t *dev, uint8_t sr1, uint8_t sr2,
                                        bool volatile_only)
{
    const uint8_t hdr[3] = {CMD_WRITE_STATUS, sr1, sr2};
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }

    /* 7.2.9: 06h is required for a non-volatile write and sets WEL;
     * 50h enables a volatile write and deliberately leaves WEL at 0. */
    if (volatile_only) {
        st = command(dev, CMD_WRITE_ENABLE_VOLATILE);
    } else {
        st = write_enable_checked(dev);
    }
    if (st != W25Q16DV_OK) {
        return st;
    }

    st = transact(dev, hdr, sizeof hdr, NULL, NULL, 0U);
    if ((st != W25Q16DV_OK) || volatile_only) {
        return st;
    }
    return wait_ready(dev, W25Q16DV_TIMEOUT_WRITE_STATUS_US);
}

w25q16dv_status_t w25q16dv_is_busy(w25q16dv_t *dev, bool *busy)
{
    uint8_t sr1 = 0U;
    w25q16dv_status_t st;

    if (!dev_ready(dev) || (busy == NULL)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = read_register(dev, CMD_READ_STATUS_1, &sr1);
    if (st == W25Q16DV_OK) {
        *busy = (sr1 & W25Q16DV_SR1_BUSY) != 0U;
    }
    return st;
}

w25q16dv_status_t w25q16dv_wait_ready(w25q16dv_t *dev, uint32_t timeout_us)
{
    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    return wait_ready(dev, timeout_us);
}

w25q16dv_status_t w25q16dv_write_enable(w25q16dv_t *dev)
{
    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    return write_enable_checked(dev);
}

w25q16dv_status_t w25q16dv_write_disable(w25q16dv_t *dev)
{
    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    return command(dev, CMD_WRITE_DISABLE);
}

/* ------------------------------------------------------------------------- */
/* Reading                                                                    */
/* ------------------------------------------------------------------------- */

static w25q16dv_status_t read_common(w25q16dv_t *dev, uint8_t opcode, size_t hdr_len,
                                     uint32_t addr, uint8_t *buf, size_t len)
{
    uint8_t hdr[5] = {opcode, 0U, 0U, 0U, DUMMY_BYTE};

    if (!dev_ready(dev) || ((buf == NULL) && (len > 0U)) ||
        !range_ok(addr, len, W25Q16DV_CAPACITY_BYTES)) {
        return W25Q16DV_ERR_PARAM;
    }
    if (len == 0U) {
        return W25Q16DV_OK;
    }
    put_addr(&hdr[1], addr);
    return transact(dev, hdr, hdr_len, NULL, buf, len);
}

w25q16dv_status_t w25q16dv_read(w25q16dv_t *dev, uint32_t addr, uint8_t *buf, size_t len)
{
    return read_common(dev, CMD_READ_DATA, 4U, addr, buf, len);
}

w25q16dv_status_t w25q16dv_fast_read(w25q16dv_t *dev, uint32_t addr, uint8_t *buf,
                                     size_t len)
{
    /* Fast Read needs one dummy byte after the address (7.2.11). */
    return read_common(dev, CMD_FAST_READ, 5U, addr, buf, len);
}

/* ------------------------------------------------------------------------- */
/* Programming                                                                */
/* ------------------------------------------------------------------------- */

w25q16dv_status_t w25q16dv_page_program(w25q16dv_t *dev, uint32_t addr,
                                        const uint8_t *data, size_t len)
{
    uint8_t hdr[4] = {CMD_PAGE_PROGRAM, 0U, 0U, 0U};
    size_t page_offset = (size_t)(addr % W25Q16DV_PAGE_SIZE);
    w25q16dv_status_t st;

    if (!dev_ready(dev) || (data == NULL) || (len == 0U) ||
        !range_ok(addr, len, W25Q16DV_CAPACITY_BYTES) ||
        (len > (W25Q16DV_PAGE_SIZE - page_offset))) {
        return W25Q16DV_ERR_PARAM;
    }

    st = write_enable_checked(dev);
    if (st != W25Q16DV_OK) {
        return st;
    }
    put_addr(&hdr[1], addr);
    st = transact(dev, hdr, sizeof hdr, data, NULL, len);
    if (st != W25Q16DV_OK) {
        return st;
    }
    return wait_ready(dev, W25Q16DV_TIMEOUT_PAGE_PROGRAM_US);
}

w25q16dv_status_t w25q16dv_write(w25q16dv_t *dev, uint32_t addr, const uint8_t *data,
                                 size_t len)
{
    if (!dev_ready(dev) || ((data == NULL) && (len > 0U)) ||
        !range_ok(addr, len, W25Q16DV_CAPACITY_BYTES)) {
        return W25Q16DV_ERR_PARAM;
    }

    while (len > 0U) {
        size_t room = W25Q16DV_PAGE_SIZE - (size_t)(addr % W25Q16DV_PAGE_SIZE);
        size_t chunk = (len < room) ? len : room;
        w25q16dv_status_t st = w25q16dv_page_program(dev, addr, data, chunk);
        if (st != W25Q16DV_OK) {
            return st;
        }
        addr += (uint32_t)chunk;
        data += chunk;
        len -= chunk;
    }
    return W25Q16DV_OK;
}

/* ------------------------------------------------------------------------- */
/* Erasing                                                                    */
/* ------------------------------------------------------------------------- */

uint32_t w25q16dv_erase_timeout_us(w25q16dv_erase_t type)
{
    switch (type) {
    case W25Q16DV_ERASE_SECTOR_4K:
        return W25Q16DV_TIMEOUT_SECTOR_ERASE_US;
    case W25Q16DV_ERASE_BLOCK_32K:
        return W25Q16DV_TIMEOUT_BLOCK32_ERASE_US;
    case W25Q16DV_ERASE_BLOCK_64K:
        return W25Q16DV_TIMEOUT_BLOCK64_ERASE_US;
    case W25Q16DV_ERASE_CHIP:
        return W25Q16DV_TIMEOUT_CHIP_ERASE_US;
    default:
        return 0U;
    }
}

w25q16dv_status_t w25q16dv_erase_start(w25q16dv_t *dev, w25q16dv_erase_t type,
                                       uint32_t addr)
{
    uint8_t hdr[4] = {0U, 0U, 0U, 0U};
    size_t hdr_len = sizeof hdr;
    uint32_t align;
    w25q16dv_status_t st;

    switch (type) {
    case W25Q16DV_ERASE_SECTOR_4K:
        hdr[0] = CMD_SECTOR_ERASE_4K;
        align = W25Q16DV_SECTOR_SIZE;
        break;
    case W25Q16DV_ERASE_BLOCK_32K:
        hdr[0] = CMD_BLOCK_ERASE_32K;
        align = W25Q16DV_BLOCK32_SIZE;
        break;
    case W25Q16DV_ERASE_BLOCK_64K:
        hdr[0] = CMD_BLOCK_ERASE_64K;
        align = W25Q16DV_BLOCK64_SIZE;
        break;
    case W25Q16DV_ERASE_CHIP:
        hdr[0] = CMD_CHIP_ERASE;
        hdr_len = 1U;
        addr = 0U;
        align = 1U;
        break;
    default:
        return W25Q16DV_ERR_PARAM;
    }

    if (!dev_ready(dev) || (addr >= W25Q16DV_CAPACITY_BYTES) || ((addr % align) != 0U)) {
        return W25Q16DV_ERR_PARAM;
    }

    st = write_enable_checked(dev);
    if (st != W25Q16DV_OK) {
        return st;
    }
    put_addr(&hdr[1], addr);
    return transact(dev, hdr, hdr_len, NULL, NULL, 0U);
}

w25q16dv_status_t w25q16dv_erase(w25q16dv_t *dev, w25q16dv_erase_t type, uint32_t addr)
{
    w25q16dv_status_t st = w25q16dv_erase_start(dev, type, addr);

    if (st != W25Q16DV_OK) {
        return st;
    }
    return wait_ready(dev, w25q16dv_erase_timeout_us(type));
}

w25q16dv_status_t w25q16dv_suspend(w25q16dv_t *dev)
{
    uint8_t sr1 = 0U;
    uint8_t sr2 = 0U;
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }

    /* 7.2.27: accepted only when BUSY = 1 and SUS = 0; otherwise ignored. */
    st = read_register(dev, CMD_READ_STATUS_1, &sr1);
    if (st == W25Q16DV_OK) {
        st = read_register(dev, CMD_READ_STATUS_2, &sr2);
    }
    if (st != W25Q16DV_OK) {
        return st;
    }
    if (((sr1 & W25Q16DV_SR1_BUSY) == 0U) || ((sr2 & W25Q16DV_SR2_SUS) != 0U)) {
        return W25Q16DV_ERR_STATE;
    }

    st = command(dev, CMD_SUSPEND);
    if (st != W25Q16DV_OK) {
        return st;
    }
    dev->hal.delay_us(dev->hal.user, W25Q16DV_DELAY_SUSPEND_US);

    /* A chip erase cannot be suspended; the chip silently ignores 75h. */
    st = read_register(dev, CMD_READ_STATUS_2, &sr2);
    if (st != W25Q16DV_OK) {
        return st;
    }
    return ((sr2 & W25Q16DV_SR2_SUS) != 0U) ? W25Q16DV_OK : W25Q16DV_ERR_STATE;
}

w25q16dv_status_t w25q16dv_resume(w25q16dv_t *dev)
{
    uint8_t sr2 = 0U;
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = read_register(dev, CMD_READ_STATUS_2, &sr2);
    if (st != W25Q16DV_OK) {
        return st;
    }
    if ((sr2 & W25Q16DV_SR2_SUS) == 0U) {
        return W25Q16DV_ERR_STATE;
    }
    st = command(dev, CMD_RESUME);
    if (st != W25Q16DV_OK) {
        return st;
    }
    /* A new suspend must not follow a resume within tSUS (7.2.27). Waiting
     * here makes back-to-back suspend/resume calls safe by construction. */
    dev->hal.delay_us(dev->hal.user, W25Q16DV_DELAY_SUSPEND_US);
    return W25Q16DV_OK;
}

/* ------------------------------------------------------------------------- */
/* Power and reset                                                            */
/* ------------------------------------------------------------------------- */

w25q16dv_status_t w25q16dv_power_down(w25q16dv_t *dev)
{
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = command(dev, CMD_POWER_DOWN);
    if (st == W25Q16DV_OK) {
        dev->hal.delay_us(dev->hal.user, W25Q16DV_DELAY_POWER_DOWN_US);
    }
    return st;
}

w25q16dv_status_t w25q16dv_release_power_down(w25q16dv_t *dev)
{
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = command(dev, CMD_RELEASE_POWER_DOWN);
    if (st == W25Q16DV_OK) {
        dev->hal.delay_us(dev->hal.user, W25Q16DV_DELAY_RELEASE_PD_US);
    }
    return st;
}

w25q16dv_status_t w25q16dv_reset(w25q16dv_t *dev)
{
    uint8_t sr1 = 0U;
    uint8_t sr2 = 0U;
    w25q16dv_status_t st;

    if (!dev_ready(dev)) {
        return W25Q16DV_ERR_PARAM;
    }

    /* 7.2.40: resetting during or while suspending an erase/program may
     * corrupt data, so refuse instead of silently risking it. */
    st = read_register(dev, CMD_READ_STATUS_1, &sr1);
    if (st == W25Q16DV_OK) {
        st = read_register(dev, CMD_READ_STATUS_2, &sr2);
    }
    if (st != W25Q16DV_OK) {
        return st;
    }
    if (((sr1 & W25Q16DV_SR1_BUSY) != 0U) || ((sr2 & W25Q16DV_SR2_SUS) != 0U)) {
        return W25Q16DV_ERR_STATE;
    }

    st = command(dev, CMD_ENABLE_RESET);
    if (st == W25Q16DV_OK) {
        st = command(dev, CMD_RESET);
    }
    if (st == W25Q16DV_OK) {
        dev->hal.delay_us(dev->hal.user, W25Q16DV_DELAY_RESET_US);
    }
    return st;
}

/* ------------------------------------------------------------------------- */
/* Security registers                                                         */
/* ------------------------------------------------------------------------- */

/* 7.2.37: register n lives at address n * 1000h; A7-A0 select the byte. */
static uint32_t security_addr(uint8_t reg, uint8_t offset)
{
    return ((uint32_t)reg << 12) | offset;
}

static bool security_reg_ok(uint8_t reg)
{
    return (reg >= 1U) && (reg <= W25Q16DV_SECURITY_REG_COUNT);
}

w25q16dv_status_t w25q16dv_security_erase(w25q16dv_t *dev, uint8_t reg)
{
    uint8_t hdr[4] = {CMD_SECURITY_ERASE, 0U, 0U, 0U};
    w25q16dv_status_t st;

    if (!dev_ready(dev) || !security_reg_ok(reg)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = write_enable_checked(dev);
    if (st != W25Q16DV_OK) {
        return st;
    }
    put_addr(&hdr[1], security_addr(reg, 0U));
    st = transact(dev, hdr, sizeof hdr, NULL, NULL, 0U);
    if (st != W25Q16DV_OK) {
        return st;
    }
    /* Erase Security Register takes tSE (7.2.37). */
    return wait_ready(dev, W25Q16DV_TIMEOUT_SECTOR_ERASE_US);
}

w25q16dv_status_t w25q16dv_security_program(w25q16dv_t *dev, uint8_t reg, uint8_t offset,
                                            const uint8_t *data, size_t len)
{
    uint8_t hdr[4] = {CMD_SECURITY_PROGRAM, 0U, 0U, 0U};
    w25q16dv_status_t st;

    if (!dev_ready(dev) || !security_reg_ok(reg) || (data == NULL) || (len == 0U) ||
        !range_ok(offset, len, W25Q16DV_SECURITY_REG_SIZE)) {
        return W25Q16DV_ERR_PARAM;
    }
    st = write_enable_checked(dev);
    if (st != W25Q16DV_OK) {
        return st;
    }
    put_addr(&hdr[1], security_addr(reg, offset));
    st = transact(dev, hdr, sizeof hdr, data, NULL, len);
    if (st != W25Q16DV_OK) {
        return st;
    }
    return wait_ready(dev, W25Q16DV_TIMEOUT_PAGE_PROGRAM_US);
}

w25q16dv_status_t w25q16dv_security_read(w25q16dv_t *dev, uint8_t reg, uint8_t offset,
                                         uint8_t *buf, size_t len)
{
    uint8_t hdr[5] = {CMD_SECURITY_READ, 0U, 0U, 0U, DUMMY_BYTE};

    if (!dev_ready(dev) || !security_reg_ok(reg) || ((buf == NULL) && (len > 0U)) ||
        !range_ok(offset, len, W25Q16DV_SECURITY_REG_SIZE)) {
        return W25Q16DV_ERR_PARAM;
    }
    if (len == 0U) {
        return W25Q16DV_OK;
    }
    put_addr(&hdr[1], security_addr(reg, offset));
    return transact(dev, hdr, sizeof hdr, NULL, buf, len);
}

/* ------------------------------------------------------------------------- */

const char *w25q16dv_status_str(w25q16dv_status_t status)
{
    switch (status) {
    case W25Q16DV_OK:
        return "OK";
    case W25Q16DV_ERR_PARAM:
        return "invalid parameter";
    case W25Q16DV_ERR_SPI:
        return "SPI transfer failed";
    case W25Q16DV_ERR_TIMEOUT:
        return "timed out waiting for BUSY to clear";
    case W25Q16DV_ERR_ID:
        return "unexpected JEDEC ID";
    case W25Q16DV_ERR_WRITE_ENABLE:
        return "write enable latch did not set";
    case W25Q16DV_ERR_STATE:
        return "invalid in current device state";
    default:
        return "unknown error";
    }
}
