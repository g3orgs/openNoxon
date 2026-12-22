#ifndef OPENNOXON_BCM4318_GPHY_H
#define OPENNOXON_BCM4318_GPHY_H

#include "bcm4318_d11.h"

/* Finish the Rev8 B6 analog setup after base PHY programming and before
 * the OFDM tables. Pass the current channel. Own the D11 window and keep
 * the MAC suspended. On failure reset the PHY before enabling the MAC. */
bool nx_d11_gphy_finish_rx_b6(const struct nx_d11_io *io, unsigned channel);

/* Initialize the OFDM receive path of G-PHY rev7, analog rev3, with the
 * BCM2050 rev8. Call after base PHY setup, using CRC-verified SPROM flags.
 * Own the D11 window and keep the MAC suspended throughout. If this fails,
 * reset the PHY before enabling the MAC. This routine does not transmit. */
bool nx_d11_gphy_init_ofdm(const struct nx_d11_io *io, uint16_t boardflags_lo);

/* Select fixed Main (0) or Aux (1) receive antenna on an initialized rev7
 * G-PHY. The D11 window must stay leased and the MAC suspended throughout.
 * After an I/O failure, retry or reset the PHY before enabling the MAC. */
bool nx_d11_gphy_set_rx_antenna(const struct nx_d11_io *io, unsigned antenna);

/* Tune an initialized G-PHY with a BCM2050 rev8 to a 2.4 GHz channel 1–13.
 * The caller must own the D11 window and keep the MAC suspended throughout.
 * After an I/O failure, keep it suspended until tuning or initialization
 * succeeds again. This function never starts the MAC or queues a frame. */
bool nx_d11_gphy_set_channel(const struct nx_d11_io *io, unsigned channel);

#endif
