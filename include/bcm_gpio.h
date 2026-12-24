// SPDX-License-Identifier: MPL-2.0 OR GPL-2.0+
/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */

#ifndef BCM_GPIO_H
#define BCM_GPIO_H

#ifdef __cplusplus
extern "C"
{
#endif

#include <types.h>

	struct system_timer; /* timing.h */

#define PIN_RGMII_MDIO 28
#define PIN_RGMII_MDC 29

	typedef enum tGpioAlternativeFunction
	{
		GPIO_AF_INPUT = 0b000,
		GPIO_AF_OUTPUT = 0b001,
		GPIO_AF_0 = 0b100,
		GPIO_AF_1 = 0b101,
		GPIO_AF_2 = 0b110,
		GPIO_AF_3 = 0b111,
		GPIO_AF_4 = 0b011,
		GPIO_AF_5 = 0b010,
	} tGpioAlternativeFunction;

	typedef enum tGpioPull
	{
		GPIO_PULL_OFF = 0b00,  // no pull
		GPIO_PULL_UP = 0b01,   // pull up
		GPIO_PULL_DOWN = 0b10, // pull down
	} tGpioPull;

	typedef struct tGpioRegs
	{
		u32 GPFSEL[6]; // 0x00-0x14 GPIO Function Select
		u32 RESERVED0;
		u32 GPSET[2]; // 0x1C-0x20 GPIO Pin Output Set
		u32 RESERVED1;
		u32 GPCLR[2]; // 0x28-0x2C GPIO Pin Output Clear
		u32 RESERVED2;
		u32 GPLEV[2]; // 0x34-0x38 GPIO Pin Level
		u32 RESERVED3;
		u32 GPEDS[2]; // 0x40-0x44 GPIO Pin Event Detect Status
		u32 RESERVED4;
		u32 GPREN[2]; // 0x4C-0x50 GPIO Pin Rising Edge Detect Enable
		u32 RESERVED5;
		u32 GPFEN[2]; // 0x58-0x5C GPIO Pin Falling Edge Detect Enable
		u32 RESERVED6;
		u32 GPHEN[2]; // 0x64-0x68 GPIO Pin High Detect Enable
		u32 RESERVED7;
		u32 GPLEN[2]; // 0x70-0x74 GPIO Pin Low Detect Enable
		u32 RESERVED8;
		u32 GPAREN[2]; // 0x7C-0x80 GPIO Pin Async Rising Edge Detect Enable
		u32 RESERVED9;
		u32 GPAFEN[2]; // 0x88-0x8C GPIO Pin Async Falling Edge Detect Enable
		u32 RESERVED10;
		u32 GPPUD;       // 0x94 BCM2835 only: GPIO Pull Up/Down Enable
		u32 GPPUDCLK[2]; // 0x98-0x9C BCM2835 only: GPIO Pull Up/Down Enable Clock
		u32 RESERVED11[17];
		u32 GPIO_PUP_PDN_CNTRL_REG[4]; // 0xe4-0xf0 BCM2711 only: GPIO Pull Up/Down Control
	} tGpioRegs;

	/*
	 * The two SoC families set a pin's pull resistor through different registers; the
	 * rest of the block is the same.  Pick the call by the pin controller's "compatible":
	 *
	 *   "brcm,bcm2711-gpio" (Pi 4, CM4)                  gpioSetPull()
	 *   "brcm,bcm2835-gpio" (Pi 3, CM3, Zero 2 W, older) gpioSetPullBcm2835()
	 *
	 * The wrong one writes registers the SoC does not have and changes no pull.
	 */
	void gpioSetPull(tGpioRegs *pGpio, u8 index, tGpioPull ePull);
	void gpioSetPullBcm2835(const struct system_timer *timer, tGpioRegs *pGpio, u8 index, tGpioPull ePull); /* waits about 4 us */
	void gpioSetAlternate(tGpioRegs *pGpio, u8 index, tGpioAlternativeFunction eAlternativeFunction);
	void gpioSetLevel(tGpioRegs *pGpio, u8 index, u8 state);

#ifdef __cplusplus
}
#endif

#endif // BCM_GPIO_H
