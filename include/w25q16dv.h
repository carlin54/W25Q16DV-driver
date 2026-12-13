/**
 * @file w25q16dv.h
 * @brief Portable driver for the Winbond W25Q16DV 16 Mbit (2 MiB) SPI NOR flash.
 *
 * The driver is platform independent. It talks to the chip through a small
 * hardware abstraction layer (::w25q16dv_hal_t) that you implement for your
 * MCU or RTOS: one full-duplex SPI transfer function, one chip-select function
 * and one microsecond delay function. A ready-made TI-RTOS / TI Drivers port
 * lives in `port/ti_rtos/`.
 *
 * All functions return a ::w25q16dv_status_t. Every blocking operation
 * (program, erase, status-register write) waits for the chip to finish with a
 * timeout taken from the datasheet's AC characteristics, so a dead or
 * disconnected chip produces ::W25Q16DV_ERR_TIMEOUT instead of a hang.
 *
 * Datasheet reference: Winbond W25Q16DV, Revision I, November 18 2014.
 *
 * @copyright Copyright (c) 2019-2026 Carlin R Connell. MIT License.
 */

#ifndef W25Q16DV_H
#define W25Q16DV_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------- */
/** @name Device geometry
 *  @{ */

/** Total capacity in bytes (16 Mbit). */
#define W25Q16DV_CAPACITY_BYTES   (2UL * 1024UL * 1024UL)
/** Largest unit that one Page Program instruction can write. */
#define W25Q16DV_PAGE_SIZE        256U
/** Smallest erasable unit (4 KiB sector). */
#define W25Q16DV_SECTOR_SIZE      4096U
/** 32 KiB erase block. */
#define W25Q16DV_BLOCK32_SIZE     (32UL * 1024UL)
/** 64 KiB erase block. */
#define W25Q16DV_BLOCK64_SIZE     (64UL * 1024UL)
/** Size of each of the three security registers. */
#define W25Q16DV_SECURITY_REG_SIZE 256U
/** Number of security registers (numbered 1 to 3). */
#define W25Q16DV_SECURITY_REG_COUNT 3U

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Expected identification values
 *  @{ */

/** JEDEC manufacturer ID for Winbond. */
#define W25Q16DV_JEDEC_MANUFACTURER 0xEFU
/** JEDEC memory type byte for the W25Q16DV. */
#define W25Q16DV_JEDEC_MEMORY_TYPE  0x40U
/** JEDEC capacity byte for the W25Q16DV (2^0x15 bytes). */
#define W25Q16DV_JEDEC_CAPACITY     0x15U
/** Device ID returned by the 90h and ABh instructions. */
#define W25Q16DV_DEVICE_ID          0x14U

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Status Register-1 bits (datasheet figure 3a)
 *  @{ */

#define W25Q16DV_SR1_BUSY 0x01U /**< Erase/write in progress. */
#define W25Q16DV_SR1_WEL  0x02U /**< Write enable latch. */
#define W25Q16DV_SR1_BP0  0x04U /**< Block protect bit 0 (non-volatile). */
#define W25Q16DV_SR1_BP1  0x08U /**< Block protect bit 1 (non-volatile). */
#define W25Q16DV_SR1_BP2  0x10U /**< Block protect bit 2 (non-volatile). */
#define W25Q16DV_SR1_TB   0x20U /**< Top/bottom protect (non-volatile). */
#define W25Q16DV_SR1_SEC  0x40U /**< Sector/block protect (non-volatile). */
#define W25Q16DV_SR1_SRP0 0x80U /**< Status register protect 0 (non-volatile). */

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Status Register-2 bits (datasheet figure 3b)
 *  @{ */

#define W25Q16DV_SR2_SRP1 0x01U /**< Status register protect 1 (non-volatile). */
#define W25Q16DV_SR2_QE   0x02U /**< Quad enable (non-volatile). */
#define W25Q16DV_SR2_LB1  0x08U /**< Security register 1 lock (OTP). */
#define W25Q16DV_SR2_LB2  0x10U /**< Security register 2 lock (OTP). */
#define W25Q16DV_SR2_LB3  0x20U /**< Security register 3 lock (OTP). */
#define W25Q16DV_SR2_CMP  0x40U /**< Complement protect (non-volatile). */
#define W25Q16DV_SR2_SUS  0x80U /**< Erase/program suspended. */

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Worst-case timings (datasheet sections 8.6-8.7, AC characteristics)
 *
 * Timeouts are the datasheet maximums. The sector erase value is the
 * 50K-100K cycle figure (400 ms); fresh parts are rated at 200 ms.
 *  @{ */

#define W25Q16DV_TIMEOUT_WRITE_STATUS_US   15000UL    /**< tW max, 15 ms. */
#define W25Q16DV_TIMEOUT_PAGE_PROGRAM_US   3000UL     /**< tPP max, 3 ms. */
#define W25Q16DV_TIMEOUT_SECTOR_ERASE_US   400000UL   /**< tSE max, 400 ms. */
#define W25Q16DV_TIMEOUT_BLOCK32_ERASE_US  800000UL   /**< tBE1 max, 800 ms. */
#define W25Q16DV_TIMEOUT_BLOCK64_ERASE_US  1000000UL  /**< tBE2 max, 1 s. */
#define W25Q16DV_TIMEOUT_CHIP_ERASE_US     10000000UL /**< tCE max, 10 s. */

#define W25Q16DV_DELAY_POWER_DOWN_US       3U  /**< tDP, /CS high to power-down. */
#define W25Q16DV_DELAY_RELEASE_PD_US       3U  /**< tRES1, power-down release. */
#define W25Q16DV_DELAY_SUSPEND_US          20U /**< tSUS, suspend latency. */
#define W25Q16DV_DELAY_RESET_US            30U /**< tRST, software reset time. */

/** @} */

/**
 * @brief Interval between BUSY polls while waiting for an operation.
 *
 * Override at compile time (e.g. `-DW25Q16DV_POLL_INTERVAL_US=10`) if your
 * delay function is coarse or you want lower latency.
 */
#ifndef W25Q16DV_POLL_INTERVAL_US
#define W25Q16DV_POLL_INTERVAL_US 100U
#endif

/* ------------------------------------------------------------------------- */

/** Result code returned by every driver function. */
typedef enum {
    W25Q16DV_OK = 0,                /**< Success. */
    W25Q16DV_ERR_PARAM = -1,        /**< Invalid argument, alignment or range. */
    W25Q16DV_ERR_SPI = -2,          /**< The HAL transfer function reported an error. */
    W25Q16DV_ERR_TIMEOUT = -3,      /**< BUSY did not clear within the datasheet maximum. */
    W25Q16DV_ERR_ID = -4,           /**< JEDEC ID did not match a W25Q16DV. */
    W25Q16DV_ERR_WRITE_ENABLE = -5, /**< WEL did not set after Write Enable. */
    W25Q16DV_ERR_STATE = -6         /**< Operation not valid in the chip's current state. */
} w25q16dv_status_t;

/**
 * @brief Platform hooks the driver needs. Implement these once per target.
 *
 * The driver never touches hardware directly; it only calls these functions.
 */
typedef struct {
    /**
     * @brief Full-duplex SPI transfer of @p len bytes (SPI mode 0 or 3, MSB first).
     *
     * @param user Value of ::w25q16dv_hal_t::user.
     * @param tx   Bytes to send, or NULL to send don't-care bytes (any value).
     * @param rx   Buffer for received bytes, or NULL to discard them.
     * @param len  Number of bytes to clock.
     * @return 0 on success, any non-zero value on failure.
     */
    int (*transfer)(void *user, const uint8_t *tx, uint8_t *rx, size_t len);

    /**
     * @brief Drive the /CS line.
     *
     * @param user     Value of ::w25q16dv_hal_t::user.
     * @param selected true to pull /CS low (select), false to release it high.
     */
    void (*chip_select)(void *user, bool selected);

    /**
     * @brief Block for at least @p us microseconds.
     *
     * Used for BUSY polling and the fixed tDP/tRES1/tSUS/tRST delays. In an
     * RTOS, sleeping here lets other tasks run during long erases.
     */
    void (*delay_us)(void *user, uint32_t us);

    /** Opaque pointer passed back to every hook (e.g. your SPI handle). */
    void *user;
} w25q16dv_hal_t;

/**
 * @brief Driver instance. Treat the members as private.
 *
 * Allocate one per physical chip (statically or on the stack) and pass it to
 * w25q16dv_init(). The driver performs no dynamic allocation and keeps no
 * global state, so several chips on different buses or chip selects work.
 */
typedef struct {
    w25q16dv_hal_t hal; /**< Copy of the platform hooks. */
    bool initialized;   /**< Set by a successful w25q16dv_init(). */
} w25q16dv_t;

/** JEDEC ID as returned by instruction 9Fh. */
typedef struct {
    uint8_t manufacturer; /**< ::W25Q16DV_JEDEC_MANUFACTURER for Winbond. */
    uint8_t memory_type;  /**< ::W25Q16DV_JEDEC_MEMORY_TYPE. */
    uint8_t capacity;     /**< ::W25Q16DV_JEDEC_CAPACITY. */
} w25q16dv_jedec_id_t;

/** Erase granularity for w25q16dv_erase() and w25q16dv_erase_start(). */
typedef enum {
    W25Q16DV_ERASE_SECTOR_4K, /**< 4 KiB sector (20h). Address must be 4 KiB aligned. */
    W25Q16DV_ERASE_BLOCK_32K, /**< 32 KiB block (52h). Address must be 32 KiB aligned. */
    W25Q16DV_ERASE_BLOCK_64K, /**< 64 KiB block (D8h). Address must be 64 KiB aligned. */
    W25Q16DV_ERASE_CHIP       /**< Whole chip (C7h). Address is ignored. */
} w25q16dv_erase_t;

/* ------------------------------------------------------------------------- */
/** @name Lifecycle
 *  @{ */

/**
 * @brief Bind the driver to a HAL, wake the chip and verify its JEDEC ID.
 *
 * Releases /CS, issues Release Power-Down (ABh) in case the chip was left
 * powered down, then reads the JEDEC ID.
 *
 * @param dev Driver instance to initialise.
 * @param hal Platform hooks; copied into @p dev, so it may be a temporary.
 * @retval W25Q16DV_OK        Chip responded with the W25Q16DV ID.
 * @retval W25Q16DV_ERR_PARAM @p dev or @p hal is NULL, or a hook is missing.
 * @retval W25Q16DV_ERR_ID    A device answered but it is not a W25Q16DV
 *                            (0x00/0xFF usually means wiring or power).
 * @retval W25Q16DV_ERR_SPI   The transfer hook failed.
 */
w25q16dv_status_t w25q16dv_init(w25q16dv_t *dev, const w25q16dv_hal_t *hal);

/**
 * @brief Put the chip into deep power-down (B9h) and detach the driver.
 *
 * Call w25q16dv_init() again before further use.
 */
w25q16dv_status_t w25q16dv_deinit(w25q16dv_t *dev);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Identification
 *  @{ */

/** @brief Read the JEDEC ID (9Fh). */
w25q16dv_status_t w25q16dv_read_jedec_id(w25q16dv_t *dev, w25q16dv_jedec_id_t *id);

/**
 * @brief Read the manufacturer and device ID (90h).
 * @param[out] manufacturer Receives 0xEF.
 * @param[out] device_id    Receives 0x14.
 */
w25q16dv_status_t w25q16dv_read_manufacturer_device_id(w25q16dv_t *dev,
                                                       uint8_t *manufacturer,
                                                       uint8_t *device_id);

/**
 * @brief Read the factory-programmed 64-bit unique ID (4Bh).
 *
 * The chip sends the ID most significant byte first; the value returned is
 * assembled in that order, so it is the same on any CPU endianness.
 */
w25q16dv_status_t w25q16dv_read_unique_id(w25q16dv_t *dev, uint64_t *unique_id);

/**
 * @brief Read from the Serial Flash Discoverable Parameters table (5Ah).
 * @param addr Byte offset into the SFDP area (0 to 255).
 */
w25q16dv_status_t w25q16dv_read_sfdp(w25q16dv_t *dev, uint8_t addr,
                                     uint8_t *buf, size_t len);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Status registers
 *  @{ */

/** @brief Read Status Register-1 (05h). See the `W25Q16DV_SR1_*` masks. */
w25q16dv_status_t w25q16dv_read_status1(w25q16dv_t *dev, uint8_t *sr1);

/** @brief Read Status Register-2 (35h). See the `W25Q16DV_SR2_*` masks. */
w25q16dv_status_t w25q16dv_read_status2(w25q16dv_t *dev, uint8_t *sr2);

/**
 * @brief Write both status registers (01h).
 *
 * Always sends both bytes. Sending only SR1 would silently clear the QE and
 * CMP bits (datasheet 7.2.9).
 *
 * @param sr1       New Status Register-1 value (bits 0-1 are read-only and ignored).
 * @param sr2       New Status Register-2 value (bit 7 is read-only; LB bits are OTP).
 * @param volatile_only true to use Write Enable for Volatile Status Register
 *                  (50h): takes effect immediately, lost at power-off, no wear.
 *                  false to use Write Enable (06h) and wait up to tW for the
 *                  non-volatile write.
 */
w25q16dv_status_t w25q16dv_write_status(w25q16dv_t *dev, uint8_t sr1, uint8_t sr2,
                                        bool volatile_only);

/** @brief Report whether an erase, program or status write is in progress. */
w25q16dv_status_t w25q16dv_is_busy(w25q16dv_t *dev, bool *busy);

/**
 * @brief Poll BUSY until it clears or @p timeout_us elapses.
 *
 * Elapsed time is counted from the delays the driver requests, so the real
 * wait is at least @p timeout_us (SPI time is not subtracted).
 *
 * @retval W25Q16DV_ERR_TIMEOUT BUSY was still set after @p timeout_us.
 */
w25q16dv_status_t w25q16dv_wait_ready(w25q16dv_t *dev, uint32_t timeout_us);

/** @brief Set the write enable latch (06h). Program and erase calls do this for you. */
w25q16dv_status_t w25q16dv_write_enable(w25q16dv_t *dev);

/** @brief Clear the write enable latch (04h). */
w25q16dv_status_t w25q16dv_write_disable(w25q16dv_t *dev);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Reading
 *  @{ */

/**
 * @brief Read @p len bytes starting at @p addr (03h, up to 50 MHz).
 * @retval W25Q16DV_ERR_PARAM The range runs past the end of the array.
 */
w25q16dv_status_t w25q16dv_read(w25q16dv_t *dev, uint32_t addr, uint8_t *buf, size_t len);

/** @brief Same as w25q16dv_read() using Fast Read (0Bh, up to 104 MHz). */
w25q16dv_status_t w25q16dv_fast_read(w25q16dv_t *dev, uint32_t addr, uint8_t *buf,
                                     size_t len);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Programming
 *
 * Flash programming can only change bits from 1 to 0. Erase the target first
 * (bytes read back as 0xFF) if you need arbitrary data.
 *  @{ */

/**
 * @brief Program up to one page (02h) and wait for completion.
 *
 * The range must not cross a 256-byte page boundary; the chip would wrap to
 * the start of the page and corrupt data, so the driver rejects it instead.
 *
 * @param len 1 to ::W25Q16DV_PAGE_SIZE bytes.
 * @retval W25Q16DV_ERR_PARAM The range crosses a page boundary or is empty.
 */
w25q16dv_status_t w25q16dv_page_program(w25q16dv_t *dev, uint32_t addr,
                                        const uint8_t *data, size_t len);

/**
 * @brief Program an arbitrary range, splitting it into page-sized writes.
 *
 * Does not erase. The range must already be erased (or the new data must only
 * clear bits).
 */
w25q16dv_status_t w25q16dv_write(w25q16dv_t *dev, uint32_t addr, const uint8_t *data,
                                 size_t len);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Erasing
 *  @{ */

/**
 * @brief Erase a sector, block or the whole chip, and wait for completion.
 *
 * @param type Erase granularity.
 * @param addr Start address, aligned to the erase size. Ignored for
 *             ::W25Q16DV_ERASE_CHIP.
 * @retval W25Q16DV_ERR_PARAM @p addr is misaligned or out of range.
 */
w25q16dv_status_t w25q16dv_erase(w25q16dv_t *dev, w25q16dv_erase_t type, uint32_t addr);

/**
 * @brief Start an erase and return immediately.
 *
 * Use w25q16dv_wait_ready() or w25q16dv_is_busy() to find out when it is
 * done, or w25q16dv_suspend() to read other sectors in the meantime.
 */
w25q16dv_status_t w25q16dv_erase_start(w25q16dv_t *dev, w25q16dv_erase_t type,
                                       uint32_t addr);

/** @brief Datasheet worst-case duration of an erase of the given type, in µs. */
uint32_t w25q16dv_erase_timeout_us(w25q16dv_erase_t type);

/**
 * @brief Suspend an in-progress sector/block erase or page program (75h).
 *
 * While suspended you may read any other location. Chip erase cannot be
 * suspended.
 *
 * @retval W25Q16DV_ERR_STATE Nothing is in progress, it is already suspended,
 *                            or the chip ignored the request (chip erase).
 */
w25q16dv_status_t w25q16dv_suspend(w25q16dv_t *dev);

/**
 * @brief Resume a suspended erase or program (7Ah). Does not wait for it to finish.
 * @retval W25Q16DV_ERR_STATE Nothing is suspended.
 */
w25q16dv_status_t w25q16dv_resume(w25q16dv_t *dev);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Power and reset
 *  @{ */

/** @brief Enter deep power-down (B9h). Only w25q16dv_release_power_down() is accepted afterwards. */
w25q16dv_status_t w25q16dv_power_down(w25q16dv_t *dev);

/** @brief Leave deep power-down (ABh) and wait tRES1. */
w25q16dv_status_t w25q16dv_release_power_down(w25q16dv_t *dev);

/**
 * @brief Software reset: Enable Reset (66h) followed by Reset (99h), then wait tRST.
 *
 * Aborts any operation in progress and clears volatile state. Refuses with
 * ::W25Q16DV_ERR_STATE while an erase/program is running or suspended, since
 * the datasheet warns that data in that area may be corrupted.
 */
w25q16dv_status_t w25q16dv_reset(w25q16dv_t *dev);

/** @} */

/* ------------------------------------------------------------------------- */
/** @name Security registers
 *
 * Three 256-byte OTP-lockable registers separate from the main array,
 * numbered 1 to 3. Lock one by setting LB1-LB3 in Status Register-2, which
 * is permanent.
 *  @{ */

/** @brief Erase security register @p reg (44h) to 0xFF and wait. */
w25q16dv_status_t w25q16dv_security_erase(w25q16dv_t *dev, uint8_t reg);

/**
 * @brief Program bytes in security register @p reg (42h) and wait.
 * @param offset Byte offset within the register; offset + len must be <= 256.
 */
w25q16dv_status_t w25q16dv_security_program(w25q16dv_t *dev, uint8_t reg, uint8_t offset,
                                            const uint8_t *data, size_t len);

/**
 * @brief Read bytes from security register @p reg (48h).
 * @param offset Byte offset within the register; offset + len must be <= 256.
 */
w25q16dv_status_t w25q16dv_security_read(w25q16dv_t *dev, uint8_t reg, uint8_t offset,
                                         uint8_t *buf, size_t len);

/** @} */

/** @brief Human-readable name of a status code, for logging. */
const char *w25q16dv_status_str(w25q16dv_status_t status);

#ifdef __cplusplus
}
#endif

#endif /* W25Q16DV_H */
