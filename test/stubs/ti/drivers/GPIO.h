/*
 * Compile-check stand-in for TI's <ti/drivers/GPIO.h>. See SPI.h.
 */
#ifndef STUB_TI_DRIVERS_GPIO_H
#define STUB_TI_DRIVERS_GPIO_H

#include <stdint.h>

typedef uint32_t GPIO_PinConfig;

#define GPIO_CFG_OUTPUT   0x00000001U
#define GPIO_CFG_OUT_HIGH 0x00000002U

int_fast16_t GPIO_setConfig(uint_least8_t index, GPIO_PinConfig pinConfig);
void GPIO_write(uint_least8_t index, unsigned int value);

#endif
