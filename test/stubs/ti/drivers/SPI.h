/*
 * Compile-check stand-in for TI's <ti/drivers/SPI.h>.
 *
 * Declares only what port/ti_rtos uses, with the same names and signatures
 * as the SimpleLink SDK, so CI can type-check the port without the SDK.
 * Never link against this.
 */
#ifndef STUB_TI_DRIVERS_SPI_H
#define STUB_TI_DRIVERS_SPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SPI_Config_ *SPI_Handle;

typedef enum { SPI_MASTER = 0, SPI_SLAVE = 1 } SPI_Mode;
typedef enum { SPI_POL0_PHA0 = 0, SPI_POL0_PHA1, SPI_POL1_PHA0, SPI_POL1_PHA1 } SPI_FrameFormat;
typedef enum { SPI_MODE_BLOCKING, SPI_MODE_CALLBACK } SPI_TransferMode;

typedef struct {
    size_t count;
    void *txBuf;
    void *rxBuf;
    void *arg;
    int status;
} SPI_Transaction;

typedef struct {
    SPI_TransferMode transferMode;
    uint32_t transferTimeout;
    void *transferCallbackFxn;
    SPI_Mode mode;
    uint32_t bitRate;
    uint32_t dataSize;
    SPI_FrameFormat frameFormat;
    void *custom;
} SPI_Params;

void SPI_Params_init(SPI_Params *params);
SPI_Handle SPI_open(uint_least8_t index, SPI_Params *params);
void SPI_close(SPI_Handle handle);
bool SPI_transfer(SPI_Handle handle, SPI_Transaction *transaction);

#endif
