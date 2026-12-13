# W25Q16DV SPI flash driver

[![CI](https://github.com/carlin54/W25Q16DV-driver/actions/workflows/ci.yml/badge.svg)](https://github.com/carlin54/W25Q16DV-driver/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

![The driver's test suite, coverage report and demo running against the simulated flash chip](docs/demo.gif)

A portable, dependency-free C99 driver for the **Winbond W25Q16DV**, a 16 Mbit
(2 MiB) SPI NOR flash chip. The driver has no global state and does no
dynamic allocation. It talks to hardware only through three function pointers
that you supply, so the same code runs on an MCU, under an RTOS, or on a PC
against a simulated chip.

It was first written in 2019 for an MSP432 board running TI-RTOS. The
original platform is still supported through the port in `port/ti_rtos/`.

## Features

- Read (03h) and Fast Read (0Bh), with range checking against the 2 MiB array
- Page program, plus a `w25q16dv_write()` helper that splits any range at page boundaries
- 4 KiB sector, 32 KiB block, 64 KiB block and chip erase, blocking or non-blocking
- Erase/program suspend and resume, with the datasheet's state rules enforced
- Status register read and write, volatile or non-volatile
- JEDEC ID, manufacturer/device ID, 64-bit unique ID and SFDP reads
- The three 256-byte security registers: erase, program and read
- Deep power-down and release, and the software reset sequence
- Every call returns a status code. Waits time out at the datasheet maximum
  instead of hanging, and `/CS` is released on every error path.

## Repository layout

```
include/w25q16dv.h            Public API, fully documented (Doxygen)
src/w25q16dv.c                Driver implementation
port/ti_rtos/                 HAL for TI-RTOS / SimpleLink TI Drivers
test/w25q16dv_sim.[ch]        Behavioural model of the chip used by the tests
test/test_w25q16dv.c          Unit tests
test/stubs/                   TI SDK header stand-ins for compile-checking the port
examples/host_demo.c          End-to-end usage example that runs on a PC
docs/                         Demo GIF and the script that renders it from real output
```

## Quick start

```c
#include "w25q16dv.h"

static w25q16dv_t flash;

int app_main(void)
{
    w25q16dv_hal_t hal = {
        .transfer    = my_spi_transfer,  /* full-duplex, MSB first, SPI mode 0 or 3 */
        .chip_select = my_cs_write,      /* true -> drive /CS low                   */
        .delay_us    = my_delay_us,
        .user        = &my_spi_bus,      /* passed back to every hook               */
    };

    if (w25q16dv_init(&flash, &hal) != W25Q16DV_OK) {
        return -1;                       /* wrong chip, wiring or power problem */
    }

    const uint8_t msg[] = "hello, flash";
    uint8_t buf[sizeof msg];

    w25q16dv_erase(&flash, W25Q16DV_ERASE_SECTOR_4K, 0x010000);
    w25q16dv_write(&flash, 0x010000, msg, sizeof msg);
    w25q16dv_fast_read(&flash, 0x010000, buf, sizeof buf);

    w25q16dv_deinit(&flash);             /* enter deep power-down */
    return 0;
}
```

[`examples/host_demo.c`](examples/host_demo.c) is the same flow with error
handling. It runs on a PC with `make example`.

## Porting

Implement the three hooks in `w25q16dv_hal_t`:

| Hook | Contract |
|---|---|
| `int transfer(void *user, const uint8_t *tx, uint8_t *rx, size_t len)` | Clock `len` bytes full-duplex. `tx == NULL` means send any filler byte; `rx == NULL` means discard. Return 0 on success. |
| `void chip_select(void *user, bool selected)` | `true` drives `/CS` low, `false` drives it high. |
| `void delay_us(void *user, uint32_t us)` | Wait at least `us` microseconds. Sleeping (rather than spinning) lets other tasks run during long erases. |

Each instruction is one `/CS`-low frame of up to two `transfer` calls (header,
then data). Busy polling uses `delay_us(W25Q16DV_POLL_INTERVAL_US)`, which
defaults to 100 µs and can be overridden at compile time.

For TI-RTOS, use the provided port:

```c
#include "w25q16dv_port_tirtos.h"

static w25q16dv_tirtos_t port;
w25q16dv_hal_t hal;

SPI_init();
GPIO_init();
w25q16dv_tirtos_open(&port, Board_SPI_MASTER, Board_SPI_MASTER_READY, 10000000, &hal);
w25q16dv_init(&flash, &hal);
```

## API overview

All functions take a `w25q16dv_t *` and return `w25q16dv_status_t`.
`w25q16dv_status_str()` turns a status into text for logging. Full
documentation is in [`include/w25q16dv.h`](include/w25q16dv.h), and `make docs`
builds it as HTML.

| Area | Functions |
|---|---|
| Lifecycle | `w25q16dv_init`, `w25q16dv_deinit` |
| Identification | `w25q16dv_read_jedec_id`, `w25q16dv_read_manufacturer_device_id`, `w25q16dv_read_unique_id`, `w25q16dv_read_sfdp` |
| Reading | `w25q16dv_read`, `w25q16dv_fast_read` |
| Programming | `w25q16dv_page_program`, `w25q16dv_write` |
| Erasing | `w25q16dv_erase`, `w25q16dv_erase_start`, `w25q16dv_erase_timeout_us`, `w25q16dv_suspend`, `w25q16dv_resume` |
| Status | `w25q16dv_read_status1/2`, `w25q16dv_write_status`, `w25q16dv_is_busy`, `w25q16dv_wait_ready`, `w25q16dv_write_enable/disable` |
| Power and reset | `w25q16dv_power_down`, `w25q16dv_release_power_down`, `w25q16dv_reset` |
| Security registers | `w25q16dv_security_erase`, `w25q16dv_security_program`, `w25q16dv_security_read` |

| Status code | Meaning |
|---|---|
| `W25Q16DV_OK` | Success |
| `W25Q16DV_ERR_PARAM` | Bad pointer, length, alignment or range; nothing was sent |
| `W25Q16DV_ERR_SPI` | The HAL `transfer` hook failed |
| `W25Q16DV_ERR_TIMEOUT` | BUSY did not clear within the datasheet maximum |
| `W25Q16DV_ERR_ID` | JEDEC ID is not `EF 40 15` (reads of `00` or `FF` usually mean wiring or power) |
| `W25Q16DV_ERR_WRITE_ENABLE` | The write enable latch did not set |
| `W25Q16DV_ERR_STATE` | The chip is busy or suspended, or it refused a suspend |

## Building and testing

The tests need only a C99 compiler and `make`. They run on Linux, macOS and
WSL.

```sh
make test         # build and run the unit tests
make sanitize     # same tests under AddressSanitizer + UndefinedBehaviorSanitizer
make coverage     # gcov line coverage of src/w25q16dv.c
make example      # run examples/host_demo.c
make port-check   # type-check the TI-RTOS port against stub SDK headers
make docs         # Doxygen HTML in build/docs/html (needs doxygen)
CC=clang make test
```

Everything builds with `-std=c99 -Wall -Wextra -Wpedantic -Wconversion
-Wsign-conversion -Werror`, among other warning flags. CI runs on GCC and
Clang, runs the sanitizers, and fails if driver line coverage drops below
100%.

### How the tests work

The unit tests don't mock individual calls. They run the real driver against
`test/w25q16dv_sim.c`, a behavioural model of the chip that decodes the SPI
byte stream the way the silicon does. It models opcodes, 24-bit addresses,
dummy bytes, the write enable latch, BUSY, page wrap-around, programming that
can only clear bits, the 8-bit versus 16-bit Write Status Register rule,
suspend and resume, power-down, and the Enable Reset/Reset pair. The model
also logs every `/CS` frame and counts protocol violations, so tests can
assert on what went over the wire. It can inject faults: a failed transfer
at any step, a chip stuck busy, or a disconnected bus. One test fails every
SPI transfer of every operation in turn and checks that the error surfaces
and `/CS` is always released.

## Hardware notes

- **Supply**: 2.7 V to 3.6 V. Decouple VCC with 100 nF close to the pin.
- **SPI**: mode 0 or 3, MSB first. Read Data (03h) is limited to 50 MHz.
  Fast Read and the other instructions run at up to 104 MHz (80 MHz on
  2.7 V to 3.0 V supplies).
- **Pins (SOIC-8 / WSON-8)**: 1 `/CS`, 2 DO, 3 `/WP`, 4 GND, 5 DI, 6 CLK,
  7 `/HOLD`, 8 VCC. This driver uses single-bit SPI only, so tie `/WP` and
  `/HOLD` high (pull-ups) if you don't use them. If `/HOLD` floats, it can
  pause transfers unpredictably.
- **/CS**: add a pull-up so the chip stays deselected while the MCU is in
  reset. The datasheet recommends `/CS` track VCC at power-up.
- **Power-up**: wait at least 20 µs (tVSL) after VCC is valid before the first
  command, and 5 ms (tPUW) before the first program or erase.
- **Timing**: worst-case program and erase times are in the header as
  `W25Q16DV_TIMEOUT_*_US`. A chip erase can take up to 10 s.
- **Endurance**: 100K program/erase cycles per sector. Spread writes out when
  you log frequently.

Datasheet: [Winbond W25Q16DV, Revision I](https://www.winbond.com/resource-files/w25q16dv_revi_nov1714_web.pdf).
The section numbers in source comments refer to this revision.

## Limitations

- Single-bit SPI only. Dual and quad reads (3Bh, 6Bh, BBh, EBh, E7h, E3h),
  quad page program (32h) and burst-with-wrap (77h) are not implemented.
- Block protection (BP/TB/SEC/CMP) is available only as raw status register
  bits, with no helpers.
- The driver is not thread-safe. Guard a shared instance with a mutex.

## License

MIT. See [LICENSE](LICENSE).
