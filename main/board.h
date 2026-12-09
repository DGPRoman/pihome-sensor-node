#pragma once

/* Pins measured on the board this firmware was written for (classic ESP32
 * DevKit, ESP32-D0WD-V3). Change them here if your wiring differs. */
#define BOARD_DHT11_GPIO 4   /* DHT11 data line, pulled up on the module */
#define BOARD_PIR_GPIO   27  /* PIR output, high while motion is seen */
#define BOARD_LED_GPIO   2   /* the DevKit's blue LED, lit while motion is seen; -1 for none */
