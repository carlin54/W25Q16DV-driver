/**
 * @file test_w25q16dv.c
 * @brief Host unit tests for the W25Q16DV driver, run against w25q16dv_sim.
 *
 * Several tests are regression tests for bugs in the original TI-RTOS
 * version of this driver; they are marked "Regression".
 */

#include <stdio.h>
#include <string.h>

#include "w25q16dv.h"
#include "w25q16dv_sim.h"

/* ------------------------------------------------------------------------- */
/* Minimal test harness                                                       */
/* ------------------------------------------------------------------------- */

static int g_checks;
static int g_failures;

#define CHECK(cond)                                                                    \
    do {                                                                               \
        g_checks++;                                                                    \
        if (!(cond)) {                                                                 \
            g_failures++;                                                              \
            fprintf(stderr, "  %s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #cond); \
        }                                                                              \
    } while (0)

#define CHECK_EQ(actual, expected)                                                    \
    do {                                                                              \
        long long a_ = (long long)(actual);                                           \
        long long e_ = (long long)(expected);                                         \
        g_checks++;                                                                   \
        if (a_ != e_) {                                                               \
            g_failures++;                                                             \
            fprintf(stderr, "  %s:%d: %s == %lld, expected %s == %lld\n", __FILE__,   \
                    __LINE__, #actual, a_, #expected, e_);                            \
        }                                                                             \
    } while (0)

#define CHECK_OK(expr) CHECK_EQ((expr), W25Q16DV_OK)

static w25q16dv_sim_t g_sim; /* 2 MiB array: keep it off the stack. */
static w25q16dv_t g_dev;

/** Fresh chip, initialised driver, empty log. */
static void setup(void)
{
    w25q16dv_hal_t hal;

    sim_power_on(&g_sim);
    hal = sim_hal(&g_sim);
    memset(&g_dev, 0, sizeof g_dev);
    if (w25q16dv_init(&g_dev, &hal) != W25Q16DV_OK) {
        fprintf(stderr, "  setup: w25q16dv_init failed\n");
        g_failures++;
    }
    sim_clear_log(&g_sim);
}

/** Every test ends with /CS released and no protocol violations. */
static void check_bus_clean(void)
{
    CHECK(!g_sim.cs_low);
    CHECK_EQ(g_sim.cs_errors, 0);
}

#define RUN(test)                                                         \
    do {                                                                  \
        int before_ = g_failures;                                         \
        setup();                                                          \
        test();                                                           \
        check_bus_clean();                                                \
        printf("%s  %s\n", (g_failures == before_) ? "PASS" : "FAIL", #test); \
    } while (0)

static void fill_pattern(uint8_t *buf, size_t len, uint8_t seed)
{
    size_t i;
    for (i = 0U; i < len; i++) {
        buf[i] = (uint8_t)(seed + i * 7U);
    }
}

static bool all_equal(const uint8_t *buf, size_t len, uint8_t value)
{
    size_t i;
    for (i = 0U; i < len; i++) {
        if (buf[i] != value) {
            return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------------------- */
/* Initialisation and identification                                          */
/* ------------------------------------------------------------------------- */

static void test_init_identifies_chip(void)
{
    w25q16dv_jedec_id_t id;

    CHECK(g_dev.initialized);
    CHECK_OK(w25q16dv_read_jedec_id(&g_dev, &id));
    CHECK_EQ(id.manufacturer, 0xEF);
    CHECK_EQ(id.memory_type, 0x40);
    CHECK_EQ(id.capacity, 0x15);
}

static void test_init_wakes_chip_from_power_down(void)
{
    w25q16dv_hal_t hal = sim_hal(&g_sim);

    g_sim.powered_down = true;
    CHECK_OK(w25q16dv_init(&g_dev, &hal));
    CHECK(!g_sim.powered_down);
}

static void test_init_rejects_wrong_or_missing_chip(void)
{
    w25q16dv_hal_t hal = sim_hal(&g_sim);

    g_sim.jedec[2] = 0x16; /* W25Q32 */
    CHECK_EQ(w25q16dv_init(&g_dev, &hal), W25Q16DV_ERR_ID);
    CHECK(!g_dev.initialized);

    sim_power_on(&g_sim);
    g_sim.disconnected = true;
    CHECK_EQ(w25q16dv_init(&g_dev, &hal), W25Q16DV_ERR_ID);
}

static void test_init_rejects_bad_arguments(void)
{
    w25q16dv_hal_t hal = sim_hal(&g_sim);
    w25q16dv_hal_t incomplete = hal;

    incomplete.delay_us = NULL;
    CHECK_EQ(w25q16dv_init(NULL, &hal), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_init(&g_dev, NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_init(&g_dev, &incomplete), W25Q16DV_ERR_PARAM);
}

static void test_uninitialised_device_is_rejected(void)
{
    w25q16dv_t fresh;
    uint8_t buf[4];

    memset(&fresh, 0, sizeof fresh);
    CHECK_EQ(w25q16dv_read(&fresh, 0U, buf, sizeof buf), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read(NULL, 0U, buf, sizeof buf), W25Q16DV_ERR_PARAM);
    CHECK_EQ(g_sim.transfers, 0);
}

static void test_manufacturer_device_id(void)
{
    uint8_t mfr = 0U;
    uint8_t dev_id = 0U;

    CHECK_OK(w25q16dv_read_manufacturer_device_id(&g_dev, &mfr, &dev_id));
    CHECK_EQ(mfr, 0xEF);
    CHECK_EQ(dev_id, 0x14);
}

/* Regression: the old driver read the ID straight into a uint64_t, which
 * byte-swaps it on a little-endian MCU. */
static void test_unique_id_is_msb_first(void)
{
    uint64_t uid = 0U;

    CHECK_OK(w25q16dv_read_unique_id(&g_dev, &uid));
    CHECK(uid == 0x0123456789ABCDEFULL);
    CHECK_EQ(g_sim.log[0].len, 5 + 8); /* opcode + 4 dummy + 8 ID bytes */
}

static void test_sfdp_signature(void)
{
    uint8_t sig[4];

    CHECK_OK(w25q16dv_read_sfdp(&g_dev, 0U, sig, sizeof sig));
    CHECK(memcmp(sig, "SFDP", 4U) == 0);
    CHECK_EQ(w25q16dv_read_sfdp(&g_dev, 254U, sig, sizeof sig), W25Q16DV_ERR_PARAM);
}

/* ------------------------------------------------------------------------- */
/* Read / program / erase                                                     */
/* ------------------------------------------------------------------------- */

static void test_fresh_chip_reads_erased(void)
{
    static uint8_t buf[1024];

    CHECK_OK(w25q16dv_read(&g_dev, 0x1000U, buf, sizeof buf));
    CHECK(all_equal(buf, sizeof buf, 0xFF));
}

static void test_page_program_round_trip(void)
{
    uint8_t out[W25Q16DV_PAGE_SIZE];
    uint8_t in[W25Q16DV_PAGE_SIZE];

    fill_pattern(out, sizeof out, 0x11U);
    CHECK_OK(w25q16dv_page_program(&g_dev, 0x2300U, out, sizeof out));
    CHECK_OK(w25q16dv_read(&g_dev, 0x2300U, in, sizeof in));
    CHECK(memcmp(in, out, sizeof in) == 0);

    memset(in, 0, sizeof in);
    CHECK_OK(w25q16dv_fast_read(&g_dev, 0x2300U, in, sizeof in));
    CHECK(memcmp(in, out, sizeof in) == 0);
}

/* The chip ignores Page Program unless WEL is set, and must be polled until
 * the program completes before anything else is accepted. */
static void test_page_program_sequence_on_the_wire(void)
{
    const uint8_t data[3] = {1U, 2U, 3U};
    int we;
    int pp;

    CHECK_OK(w25q16dv_page_program(&g_dev, 0x012345U, data, sizeof data));
    we = sim_find_frame(&g_sim, 0x06U);
    pp = sim_find_frame(&g_sim, 0x02U);
    CHECK(we >= 0);
    CHECK(pp > we);
    CHECK_EQ(g_sim.log[pp].len, 4 + 3);
    CHECK_EQ(g_sim.log[pp].head[1], 0x01);
    CHECK_EQ(g_sim.log[pp].head[2], 0x23);
    CHECK_EQ(g_sim.log[pp].head[3], 0x45);
    /* Driver waited for BUSY to clear before returning. */
    CHECK_EQ(g_sim.sr1 & W25Q16DV_SR1_BUSY, 0);
}

static void test_fast_read_sends_dummy_byte(void)
{
    uint8_t buf[2];

    CHECK_OK(w25q16dv_fast_read(&g_dev, 0x000102U, buf, sizeof buf));
    CHECK_EQ(g_sim.log[0].head[0], 0x0B);
    CHECK_EQ(g_sim.log[0].len, 5 + 2);
}

static void test_program_only_clears_bits(void)
{
    const uint8_t first = 0xF0U;
    const uint8_t second = 0x3CU;
    uint8_t got = 0U;

    CHECK_OK(w25q16dv_page_program(&g_dev, 0x10U, &first, 1U));
    CHECK_OK(w25q16dv_page_program(&g_dev, 0x10U, &second, 1U));
    CHECK_OK(w25q16dv_read(&g_dev, 0x10U, &got, 1U));
    CHECK_EQ(got, 0xF0 & 0x3C);
}

/* Regression: the old pageProgram() let writes wrap around the page. */
static void test_page_program_rejects_page_crossing(void)
{
    uint8_t data[W25Q16DV_PAGE_SIZE + 1U];

    memset(data, 0, sizeof data);
    CHECK_EQ(w25q16dv_page_program(&g_dev, 0x00F0U, data, 0x20U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_page_program(&g_dev, 0U, data, sizeof data), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_page_program(&g_dev, 0U, data, 0U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_page_program(&g_dev, W25Q16DV_CAPACITY_BYTES, data, 1U),
             W25Q16DV_ERR_PARAM);
    CHECK_EQ(g_sim.transfers, 0);
    CHECK(all_equal(g_sim.mem, 0x200U, 0xFF));
}

static void test_write_spans_pages(void)
{
    static uint8_t out[700];
    static uint8_t in[700];
    const uint32_t addr = 0x30F0U; /* Starts 16 bytes before a page boundary. */

    fill_pattern(out, sizeof out, 0x42U);
    CHECK_OK(w25q16dv_write(&g_dev, addr, out, sizeof out));
    CHECK_OK(w25q16dv_read(&g_dev, addr, in, sizeof in));
    CHECK(memcmp(in, out, sizeof in) == 0);
    /* 16 + 256 + 256 + 172 bytes = four page programs. */
    {
        size_t i;
        int programs = 0;
        for (i = 0U; i < g_sim.log_len; i++) {
            programs += (g_sim.log[i].head[0] == 0x02U) ? 1 : 0;
        }
        CHECK_EQ(programs, 4);
    }
    /* Neighbours untouched. */
    CHECK_EQ(g_sim.mem[addr - 1U], 0xFF);
    CHECK_EQ(g_sim.mem[addr + sizeof out], 0xFF);
}

static void test_read_bounds(void)
{
    uint8_t buf[8];

    CHECK_OK(w25q16dv_read(&g_dev, W25Q16DV_CAPACITY_BYTES - 8U, buf, sizeof buf));
    CHECK_EQ(w25q16dv_read(&g_dev, W25Q16DV_CAPACITY_BYTES - 7U, buf, sizeof buf),
             W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read(&g_dev, 0U, NULL, 1U), W25Q16DV_ERR_PARAM);
    CHECK_OK(w25q16dv_read(&g_dev, 0U, NULL, 0U));
}

static void test_sector_erase_is_local(void)
{
    memset(g_sim.mem, 0x00, 3U * W25Q16DV_SECTOR_SIZE);

    CHECK_OK(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_SECTOR_4K, W25Q16DV_SECTOR_SIZE));
    CHECK(all_equal(&g_sim.mem[0], W25Q16DV_SECTOR_SIZE, 0x00));
    CHECK(all_equal(&g_sim.mem[W25Q16DV_SECTOR_SIZE], W25Q16DV_SECTOR_SIZE, 0xFF));
    CHECK(all_equal(&g_sim.mem[2U * W25Q16DV_SECTOR_SIZE], W25Q16DV_SECTOR_SIZE, 0x00));
    CHECK(sim_find_frame(&g_sim, 0x06U) < sim_find_frame(&g_sim, 0x20U));
}

static void test_block_and_chip_erase(void)
{
    memset(g_sim.mem, 0x00, sizeof g_sim.mem);

    CHECK_OK(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_BLOCK_32K, W25Q16DV_BLOCK32_SIZE));
    CHECK(all_equal(&g_sim.mem[W25Q16DV_BLOCK32_SIZE], W25Q16DV_BLOCK32_SIZE, 0xFF));
    CHECK_EQ(g_sim.mem[W25Q16DV_BLOCK32_SIZE - 1U], 0x00);

    CHECK_OK(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_BLOCK_64K, 2U * W25Q16DV_BLOCK64_SIZE));
    CHECK(all_equal(&g_sim.mem[2U * W25Q16DV_BLOCK64_SIZE], W25Q16DV_BLOCK64_SIZE, 0xFF));
    CHECK_EQ(g_sim.mem[3U * W25Q16DV_BLOCK64_SIZE], 0x00);

    CHECK_OK(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_CHIP, 0U));
    CHECK(all_equal(g_sim.mem, sizeof g_sim.mem, 0xFF));
}

static void test_erase_rejects_misaligned_address(void)
{
    CHECK_EQ(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_SECTOR_4K, 0x1001U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_BLOCK_32K, 0x1000U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_BLOCK_64K, 0x8000U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_SECTOR_4K, W25Q16DV_CAPACITY_BYTES),
             W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_erase(&g_dev, (w25q16dv_erase_t)42, 0U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(g_sim.transfers, 0);
}

/* ------------------------------------------------------------------------- */
/* Busy handling, timeouts and errors                                         */
/* ------------------------------------------------------------------------- */

/* Regression: the old erase loops spun forever if BUSY never cleared. */
static void test_stuck_busy_times_out(void)
{
    g_sim.stuck_busy = true;

    CHECK_EQ(w25q16dv_erase(&g_dev, W25Q16DV_ERASE_SECTOR_4K, 0U), W25Q16DV_ERR_TIMEOUT);
    CHECK(g_sim.total_delay_us >= W25Q16DV_TIMEOUT_SECTOR_ERASE_US);
    CHECK(g_sim.total_delay_us < W25Q16DV_TIMEOUT_SECTOR_ERASE_US + 2U * W25Q16DV_POLL_INTERVAL_US);
}

/* Regression: the old pageProgram() returned silently if the chip was busy. */
static void test_program_while_busy_reports_state_error(void)
{
    const uint8_t data = 0x00U;

    g_sim.op_polls = 1000U;
    CHECK_OK(w25q16dv_erase_start(&g_dev, W25Q16DV_ERASE_SECTOR_4K, 0U));
    CHECK_EQ(w25q16dv_page_program(&g_dev, 0x5000U, &data, 1U), W25Q16DV_ERR_STATE);
    CHECK_EQ(g_sim.mem[0x5000U], 0xFF);
}

static void test_write_enable_failure_is_reported(void)
{
    const uint8_t data = 0x00U;

    /* MISO stuck low: status reads 0x00, so WEL never appears set. */
    g_sim.disconnected = true;
    CHECK_EQ(w25q16dv_page_program(&g_dev, 0U, &data, 1U), W25Q16DV_ERR_WRITE_ENABLE);
}

static void test_spi_error_releases_chip_select(void)
{
    uint8_t buf[4];

    g_sim.fail_transfer_n = 2U; /* Header succeeds, data phase fails. */
    CHECK_EQ(w25q16dv_read(&g_dev, 0U, buf, sizeof buf), W25Q16DV_ERR_SPI);
    CHECK(!g_sim.cs_low);
}

static void test_is_busy_and_wait_ready(void)
{
    bool busy = false;

    g_sim.op_polls = 5U;
    CHECK_OK(w25q16dv_erase_start(&g_dev, W25Q16DV_ERASE_SECTOR_4K, 0U));
    CHECK_OK(w25q16dv_is_busy(&g_dev, &busy));
    CHECK(busy);
    CHECK_OK(w25q16dv_wait_ready(&g_dev, 1000U));
    CHECK_OK(w25q16dv_is_busy(&g_dev, &busy));
    CHECK(!busy);
}

/* ------------------------------------------------------------------------- */
/* Status registers                                                           */
/* ------------------------------------------------------------------------- */

/* Regression: the old writeStatusRegister() never sent Write Enable, so the
 * chip ignored it. Also checks both bytes are sent, so QE survives. */
static void test_write_status_non_volatile(void)
{
    uint8_t sr1 = 0U;
    uint8_t sr2 = 0U;
    int we;
    int wsr;

    CHECK_OK(w25q16dv_write_status(&g_dev, W25Q16DV_SR1_BP0, W25Q16DV_SR2_QE, false));
    we = sim_find_frame(&g_sim, 0x06U);
    wsr = sim_find_frame(&g_sim, 0x01U);
    CHECK(we >= 0);
    CHECK(wsr > we);
    CHECK_EQ(g_sim.log[wsr].len, 3);

    CHECK_OK(w25q16dv_read_status1(&g_dev, &sr1));
    CHECK_OK(w25q16dv_read_status2(&g_dev, &sr2));
    CHECK_EQ(sr1 & (W25Q16DV_SR1_BP0 | W25Q16DV_SR1_WEL | W25Q16DV_SR1_BUSY), W25Q16DV_SR1_BP0);
    CHECK_EQ(sr2 & W25Q16DV_SR2_QE, W25Q16DV_SR2_QE);
}

static void test_write_status_volatile(void)
{
    uint8_t sr2 = 0U;

    CHECK_OK(w25q16dv_write_status(&g_dev, 0U, W25Q16DV_SR2_QE, true));
    CHECK(sim_find_frame(&g_sim, 0x50U) >= 0);
    CHECK_EQ(sim_find_frame(&g_sim, 0x06U), -1);
    CHECK_OK(w25q16dv_read_status2(&g_dev, &sr2));
    CHECK_EQ(sr2 & W25Q16DV_SR2_QE, W25Q16DV_SR2_QE);
}

static void test_write_enable_and_disable(void)
{
    uint8_t sr1 = 0U;

    CHECK_OK(w25q16dv_write_enable(&g_dev));
    CHECK_OK(w25q16dv_read_status1(&g_dev, &sr1));
    CHECK(sr1 & W25Q16DV_SR1_WEL);
    CHECK_OK(w25q16dv_write_disable(&g_dev));
    CHECK_OK(w25q16dv_read_status1(&g_dev, &sr1));
    CHECK(!(sr1 & W25Q16DV_SR1_WEL));
}

/* ------------------------------------------------------------------------- */
/* Suspend / resume, power, reset                                             */
/* ------------------------------------------------------------------------- */

static void test_suspend_and_resume_erase(void)
{
    uint8_t sr2 = 0U;
    uint8_t byte = 0U;
    bool busy = true;

    g_sim.mem[0x8000U] = 0x5AU; /* In another sector: must stay readable. */
    g_sim.op_polls = 50U;
    CHECK_OK(w25q16dv_erase_start(&g_dev, W25Q16DV_ERASE_SECTOR_4K, 0U));
    CHECK_OK(w25q16dv_suspend(&g_dev));
    CHECK_OK(w25q16dv_read_status2(&g_dev, &sr2));
    CHECK(sr2 & W25Q16DV_SR2_SUS);
    CHECK_OK(w25q16dv_is_busy(&g_dev, &busy));
    CHECK(!busy);
    CHECK_OK(w25q16dv_read(&g_dev, 0x8000U, &byte, 1U));
    CHECK_EQ(byte, 0x5A);

    CHECK_EQ(w25q16dv_reset(&g_dev), W25Q16DV_ERR_STATE); /* Unsafe while suspended. */

    CHECK_OK(w25q16dv_resume(&g_dev));
    CHECK_OK(w25q16dv_is_busy(&g_dev, &busy));
    CHECK(busy);
    CHECK_OK(w25q16dv_wait_ready(&g_dev, W25Q16DV_TIMEOUT_SECTOR_ERASE_US));
    CHECK_OK(w25q16dv_read_status2(&g_dev, &sr2));
    CHECK(!(sr2 & W25Q16DV_SR2_SUS));
}

static void test_suspend_invalid_states(void)
{
    CHECK_EQ(w25q16dv_suspend(&g_dev), W25Q16DV_ERR_STATE); /* Idle. */
    CHECK_EQ(w25q16dv_resume(&g_dev), W25Q16DV_ERR_STATE);  /* Not suspended. */

    g_sim.op_polls = 50U;
    CHECK_OK(w25q16dv_erase_start(&g_dev, W25Q16DV_ERASE_CHIP, 0U));
    CHECK_EQ(w25q16dv_suspend(&g_dev), W25Q16DV_ERR_STATE); /* Chip erase can't suspend. */
    CHECK_OK(w25q16dv_wait_ready(&g_dev, W25Q16DV_TIMEOUT_CHIP_ERASE_US));
}

/* Regression: the old powerDown() sent ABh (release) instead of B9h. */
static void test_power_down_and_release(void)
{
    w25q16dv_jedec_id_t id;

    CHECK_OK(w25q16dv_power_down(&g_dev));
    CHECK_EQ(g_sim.log[0].head[0], 0xB9);
    CHECK(g_sim.powered_down);
    CHECK(g_sim.total_delay_us >= W25Q16DV_DELAY_POWER_DOWN_US);

    CHECK_OK(w25q16dv_release_power_down(&g_dev));
    CHECK(!g_sim.powered_down);
    CHECK_OK(w25q16dv_read_jedec_id(&g_dev, &id));
    CHECK_EQ(id.manufacturer, 0xEF);
}

static void test_deinit_powers_down(void)
{
    uint8_t buf[1];

    CHECK_OK(w25q16dv_deinit(&g_dev));
    CHECK(g_sim.powered_down);
    CHECK_EQ(w25q16dv_read(&g_dev, 0U, buf, 1U), W25Q16DV_ERR_PARAM);
}

static void test_reset_sequence(void)
{
    uint8_t sr1 = 0U;
    int en;
    int rst;

    CHECK_OK(w25q16dv_write_enable(&g_dev));
    CHECK_OK(w25q16dv_reset(&g_dev));
    en = sim_find_frame(&g_sim, 0x66U);
    rst = sim_find_frame(&g_sim, 0x99U);
    CHECK(en >= 0);
    CHECK_EQ(rst, en + 1);
    CHECK(g_sim.total_delay_us >= W25Q16DV_DELAY_RESET_US);
    CHECK_OK(w25q16dv_read_status1(&g_dev, &sr1));
    CHECK(!(sr1 & W25Q16DV_SR1_WEL)); /* Volatile state cleared. */
}

/* ------------------------------------------------------------------------- */
/* Security registers                                                         */
/* ------------------------------------------------------------------------- */

/* Regression: the old security erase/program never sent Write Enable. */
static void test_security_registers(void)
{
    const uint8_t secret[4] = {0xDEU, 0xADU, 0xBEU, 0xEFU};
    uint8_t got[4];
    int pr;

    CHECK_OK(w25q16dv_security_program(&g_dev, 2U, 0x10U, secret, sizeof secret));
    pr = sim_find_frame(&g_sim, 0x42U);
    CHECK(pr > sim_find_frame(&g_sim, 0x06U));
    CHECK_EQ(g_sim.log[pr].head[1], 0x00);
    CHECK_EQ(g_sim.log[pr].head[2], 0x20); /* Register 2 lives at 0x002000. */
    CHECK_EQ(g_sim.log[pr].head[3], 0x10);

    CHECK_OK(w25q16dv_security_read(&g_dev, 2U, 0x10U, got, sizeof got));
    CHECK(memcmp(got, secret, sizeof got) == 0);
    CHECK(all_equal(g_sim.security[0], W25Q16DV_SECURITY_REG_SIZE, 0xFF));

    CHECK_OK(w25q16dv_security_erase(&g_dev, 2U));
    CHECK_OK(w25q16dv_security_read(&g_dev, 2U, 0x10U, got, sizeof got));
    CHECK(all_equal(got, sizeof got, 0xFF));
}

static void test_security_register_bounds(void)
{
    uint8_t buf[2] = {0U, 0U};

    CHECK_EQ(w25q16dv_security_erase(&g_dev, 0U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_erase(&g_dev, 4U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_read(&g_dev, 1U, 255U, buf, 2U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_program(&g_dev, 1U, 255U, buf, 2U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(g_sim.transfers, 0);
}

/* ------------------------------------------------------------------------- */
/* Error-path sweeps                                                          */
/* ------------------------------------------------------------------------- */

static void test_every_call_rejects_null_device(void)
{
    uint8_t b = 0U;
    uint64_t u = 0U;
    bool busy = false;
    w25q16dv_jedec_id_t id;

    CHECK_EQ(w25q16dv_deinit(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_jedec_id(NULL, &id), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_jedec_id(&g_dev, NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_manufacturer_device_id(NULL, &b, &b), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_manufacturer_device_id(&g_dev, NULL, &b), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_unique_id(NULL, &u), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_unique_id(&g_dev, NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_sfdp(NULL, 0U, &b, 1U), W25Q16DV_ERR_PARAM);
    CHECK_OK(w25q16dv_read_sfdp(&g_dev, 0U, NULL, 0U));
    CHECK_EQ(w25q16dv_read_status1(NULL, &b), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_status1(&g_dev, NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_status2(NULL, &b), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_read_status2(&g_dev, NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_write_status(NULL, 0U, 0U, true), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_is_busy(NULL, &busy), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_is_busy(&g_dev, NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_wait_ready(NULL, 0U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_write_enable(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_write_disable(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_fast_read(NULL, 0U, &b, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_page_program(NULL, 0U, &b, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_page_program(&g_dev, 0U, NULL, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_write(NULL, 0U, &b, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_write(&g_dev, 0U, NULL, 1U), W25Q16DV_ERR_PARAM);
    CHECK_OK(w25q16dv_write(&g_dev, 0U, NULL, 0U));
    CHECK_EQ(w25q16dv_erase(NULL, W25Q16DV_ERASE_SECTOR_4K, 0U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_suspend(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_resume(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_power_down(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_release_power_down(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_reset(NULL), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_erase(NULL, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_program(NULL, 1U, 0U, &b, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_program(&g_dev, 1U, 0U, NULL, 1U), W25Q16DV_ERR_PARAM);
    CHECK_EQ(w25q16dv_security_read(NULL, 1U, 0U, &b, 1U), W25Q16DV_ERR_PARAM);
    CHECK_OK(w25q16dv_security_read(&g_dev, 1U, 0U, NULL, 0U));
    CHECK_EQ(w25q16dv_erase_timeout_us((w25q16dv_erase_t)42), 0);
    CHECK_EQ(g_sim.transfers, 0);
}

/* Operations exercised by the SPI-failure sweep. Each prepares any state it
 * needs, then arms the fault g_fail_after transfers later. */
static unsigned g_fail_after;

static void arm_fault(void)
{
    g_sim.fail_transfer_n = g_sim.transfers + g_fail_after;
}

static w25q16dv_status_t op_init(void)
{
    w25q16dv_hal_t hal = sim_hal(&g_sim);
    arm_fault();
    return w25q16dv_init(&g_dev, &hal);
}

static w25q16dv_status_t op_ids(void)
{
    w25q16dv_jedec_id_t id;
    uint8_t a = 0U;
    uint8_t b = 0U;
    uint64_t u = 0U;
    w25q16dv_status_t st;
    arm_fault();
    st = w25q16dv_read_jedec_id(&g_dev, &id);
    if (st == W25Q16DV_OK) {
        st = w25q16dv_read_manufacturer_device_id(&g_dev, &a, &b);
    }
    if (st == W25Q16DV_OK) {
        st = w25q16dv_read_unique_id(&g_dev, &u);
    }
    return st;
}

static w25q16dv_status_t op_status(void)
{
    uint8_t sr = 0U;
    bool busy = false;
    w25q16dv_status_t st;
    arm_fault();
    st = w25q16dv_read_status1(&g_dev, &sr);
    if (st == W25Q16DV_OK) {
        st = w25q16dv_read_status2(&g_dev, &sr);
    }
    if (st == W25Q16DV_OK) {
        st = w25q16dv_is_busy(&g_dev, &busy);
    }
    if (st == W25Q16DV_OK) {
        st = w25q16dv_write_disable(&g_dev);
    }
    return st;
}

static w25q16dv_status_t op_write_status(void)
{
    arm_fault();
    return w25q16dv_write_status(&g_dev, 0U, W25Q16DV_SR2_QE, false);
}

static w25q16dv_status_t op_program(void)
{
    static const uint8_t data[300] = {0};
    arm_fault();
    return w25q16dv_write(&g_dev, 0x100U, data, sizeof data);
}

static w25q16dv_status_t op_erase(void)
{
    arm_fault();
    return w25q16dv_erase(&g_dev, W25Q16DV_ERASE_BLOCK_64K, 0U);
}

static w25q16dv_status_t op_suspend_resume(void)
{
    w25q16dv_status_t st;
    g_sim.op_polls = 100U;
    if (w25q16dv_erase_start(&g_dev, W25Q16DV_ERASE_SECTOR_4K, 0U) != W25Q16DV_OK) {
        return W25Q16DV_ERR_STATE;
    }
    arm_fault();
    st = w25q16dv_suspend(&g_dev);
    if (st == W25Q16DV_OK) {
        st = w25q16dv_resume(&g_dev);
    }
    return st;
}

static w25q16dv_status_t op_power_and_reset(void)
{
    w25q16dv_status_t st;
    arm_fault();
    st = w25q16dv_reset(&g_dev);
    if (st == W25Q16DV_OK) {
        st = w25q16dv_power_down(&g_dev);
    }
    if (st == W25Q16DV_OK) {
        st = w25q16dv_release_power_down(&g_dev);
    }
    return st;
}

static w25q16dv_status_t op_security(void)
{
    const uint8_t data[2] = {1U, 2U};
    uint8_t buf[2];
    w25q16dv_status_t st;
    arm_fault();
    st = w25q16dv_security_erase(&g_dev, 3U);
    if (st == W25Q16DV_OK) {
        st = w25q16dv_security_program(&g_dev, 3U, 0U, data, sizeof data);
    }
    if (st == W25Q16DV_OK) {
        st = w25q16dv_security_read(&g_dev, 3U, 0U, buf, sizeof buf);
    }
    return st;
}

static w25q16dv_status_t op_sfdp(void)
{
    uint8_t buf[4];
    arm_fault();
    return w25q16dv_read_sfdp(&g_dev, 0U, buf, sizeof buf);
}

/* Fail every SPI transfer of every operation in turn: the error must surface
 * as W25Q16DV_ERR_SPI and /CS must always end up released. */
static void test_spi_failure_at_every_step(void)
{
    static w25q16dv_status_t (*const ops[])(void) = {
        op_init, op_ids, op_status, op_write_status, op_program, op_erase,
        op_suspend_resume, op_power_and_reset, op_security, op_sfdp,
    };
    size_t i;

    for (i = 0U; i < sizeof ops / sizeof ops[0]; i++) {
        int spi_errors = 0;
        bool completed = false;
        for (g_fail_after = 1U; !completed && (g_fail_after < 100U); g_fail_after++) {
            w25q16dv_status_t st;
            setup();
            st = ops[i]();
            if (st == W25Q16DV_ERR_SPI) {
                spi_errors++;
            } else {
                CHECK_OK(st); /* Fault armed past the last transfer. */
                completed = true;
            }
            CHECK(!g_sim.cs_low);
            CHECK_EQ(g_sim.cs_errors, 0);
        }
        CHECK(completed);
        CHECK(spi_errors > 0);
    }
    setup(); /* Leave a clean state for RUN's bus check. */
}

static void test_status_strings(void)
{
    int code;

    for (code = W25Q16DV_ERR_STATE; code <= W25Q16DV_OK; code++) {
        CHECK(strcmp(w25q16dv_status_str((w25q16dv_status_t)code), "unknown error") != 0);
    }
    CHECK(strcmp(w25q16dv_status_str(W25Q16DV_OK), "OK") == 0);
    CHECK(strcmp(w25q16dv_status_str((w25q16dv_status_t)-99), "unknown error") == 0);
    CHECK_EQ(w25q16dv_erase_timeout_us(W25Q16DV_ERASE_CHIP), W25Q16DV_TIMEOUT_CHIP_ERASE_US);
}

/* ------------------------------------------------------------------------- */

int main(void)
{
    RUN(test_init_identifies_chip);
    RUN(test_init_wakes_chip_from_power_down);
    RUN(test_init_rejects_wrong_or_missing_chip);
    RUN(test_init_rejects_bad_arguments);
    RUN(test_uninitialised_device_is_rejected);
    RUN(test_manufacturer_device_id);
    RUN(test_unique_id_is_msb_first);
    RUN(test_sfdp_signature);

    RUN(test_fresh_chip_reads_erased);
    RUN(test_page_program_round_trip);
    RUN(test_page_program_sequence_on_the_wire);
    RUN(test_fast_read_sends_dummy_byte);
    RUN(test_program_only_clears_bits);
    RUN(test_page_program_rejects_page_crossing);
    RUN(test_write_spans_pages);
    RUN(test_read_bounds);
    RUN(test_sector_erase_is_local);
    RUN(test_block_and_chip_erase);
    RUN(test_erase_rejects_misaligned_address);

    RUN(test_stuck_busy_times_out);
    RUN(test_program_while_busy_reports_state_error);
    RUN(test_write_enable_failure_is_reported);
    RUN(test_spi_error_releases_chip_select);
    RUN(test_is_busy_and_wait_ready);

    RUN(test_write_status_non_volatile);
    RUN(test_write_status_volatile);
    RUN(test_write_enable_and_disable);

    RUN(test_suspend_and_resume_erase);
    RUN(test_suspend_invalid_states);
    RUN(test_power_down_and_release);
    RUN(test_deinit_powers_down);
    RUN(test_reset_sequence);

    RUN(test_security_registers);
    RUN(test_security_register_bounds);
    RUN(test_every_call_rejects_null_device);
    RUN(test_spi_failure_at_every_step);
    RUN(test_status_strings);

    printf("\n%d checks, %d failed\n", g_checks, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
