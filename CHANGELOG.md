# Changelog

## 2.0.0 - 2026-12

A rewrite of the 2019 TI-RTOS driver into a portable, tested library. The API
is not source-compatible with 1.x.

### Changed

- The driver is platform independent. Hardware access goes through
  `w25q16dv_hal_t` (SPI transfer, chip select, delay). The TI-RTOS code moved
  to `port/ti_rtos/`.
- A `w25q16dv_t` instance replaces the global SPI handle and transaction, so
  several chips can be driven at once.
- Every function returns `w25q16dv_status_t` instead of `void` with debug
  prints.
- Addresses are byte addresses throughout. 1.x mixed sector, block and byte
  numbering.
- The `W2Q16DV_*` / `W25Q16DV_*` camelCase names became a consistent
  `w25q16dv_*` snake_case API.
- The 15 single-bit status getters were replaced by `W25Q16DV_SR1_*` /
  `W25Q16DV_SR2_*` masks over `w25q16dv_read_status1/2()`.

### Fixed

- `powerDown()` sent Release Power-Down (ABh) instead of Power-Down (B9h).
  `releasePowerDown()` was declared but never implemented.
- `sectorProtect()` returned the SRP0 bit and `statusRegisterProtect0()`
  returned BP2.
- `init()` reconfigured `/CS` as output-low at the end, which left the chip
  selected.
- `init()` hung in `while (1)` if the SPI instance failed to open.
- Write Status Register, Erase Security Register and Program Security
  Register were sent without Write Enable, so the chip ignored them.
- `pageProgram()` returned silently when the chip was busy, never waited for
  the program to finish, and let writes wrap around the page.
- Erase waits spun forever if BUSY never cleared. They now time out at the
  datasheet maximum.
- The unique ID was read straight into a `uint64_t`, which byte-swapped it on
  little-endian CPUs.
- The hardware test's `dump()` called `free()` on a static array and never
  terminated its padding loop.

### Added

- `w25q16dv_write()` for multi-page writes, non-blocking `w25q16dv_erase_start()`,
  `w25q16dv_wait_ready()` and `w25q16dv_reset()` with safety checks.
- A behavioural chip simulator and unit tests at 100% driver line coverage,
  plus sanitizer builds.
- Makefile, Doxygen configuration, GitHub Actions CI and a host-runnable
  example.

## 1.0.0 - 2020-02

- First upload: TI-RTOS driver for MSP432 and a hardware smoke test.
