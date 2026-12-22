#ifndef OPENNOXON_STANDALONE_BOARD_ETH_H
#define OPENNOXON_STANDALONE_BOARD_ETH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Probe for an advancing hardware clock and establish a local time origin. */
bool nx_board_clock_init(void);

/* 1 when the 25 MHz DCO2 is active, 0 for an unknown board clock,
 * 2 when the settings did not read back. */
unsigned nx_eth_clock_start(void);

/* The hardware lab build requires the device's commissioned MAC address.
 * Returns false if the timer, DMA mapping or MACB/PHY cannot be brought up. */
bool nx_board_eth_init(uint8_t mac[6]);
bool nx_board_link(void);
int nx_board_transmit(void *context, const uint8_t *frame, size_t size);
int nx_board_receive(uint8_t *frame, size_t capacity);
uint32_t nx_board_millis(void *context);

#endif
