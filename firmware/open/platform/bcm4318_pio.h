#ifndef OPENNOXON_BCM4318_PIO_H
#define OPENNOXON_BCM4318_PIO_H

#include "bcm4318_d11.h"

enum { NX_D11_PIO_MAX_WIRE = 0x700, NX_D11_TX_MAX_MPDU = 1700 };

struct nx_d11_pio_rx_stats {
    uint32_t ctl_last, frame_ready, data_ready, timeouts, io_errors;
    uint32_t fcs_flag, fcs_mismatch, decrypt_attempted, decrypt_error;
    uint32_t phy_error, length_error, channel_error, frames;
    uint32_t ofdm_headers, ofdm_frames, aux_headers, aux_frames;
    uint32_t phy_status_error, plcp_rate_error; /* Disjoint parts of phy_error. */
    uint32_t plcp_crc_ok, plcp_bit1, plcp_last_phy, plcp_last_signal, plcp_last_length;
    uint32_t phy_bit1_frames; /* Valid rate and FCS despite PHY status bit 1. */
};

struct nx_d11_pio_rx {
    bool enabled;
    bool awaiting_data;
    bool capture_bad_fcs;
    struct nx_d11_pio_rx_stats stats;
    /* Optional after enable. Must not access D11 or re-enter receive. */
    void (*service)(void);
};

struct nx_d11_pio_frame {
    const uint8_t *mpdu;
    size_t length;
    uint8_t channel; /* IEEE channel number, or zero if unknown. */
    uint8_t jssi;    /* Raw PHY measurement. Calibration is board-specific. */
    uint8_t rate;    /* PLCP SIGNAL byte for CCK, low nibble for OFDM. */
    bool ofdm;
    bool bad_fcs; /* DROPPED: untrusted 24-byte address header for diagnostics only. */
};

enum nx_d11_pio_result {
    NX_D11_PIO_IDLE,
    NX_D11_PIO_FRAME,
    NX_D11_PIO_DROPPED,
    NX_D11_PIO_TIMEOUT,
    NX_D11_PIO_IO_ERROR,
};

/* After OpenFWWF initvals, with the Rev9 MAC still suspended, enable direct
 * FIFO receive on engine 0. The I/O callbacks use logical little-endian D11
 * values. PC Card read32 must read the low halfword before the high halfword. */
bool nx_d11_pio_enable(struct nx_d11_pio_rx *rx, const struct nx_d11_io *io,
                       unsigned core_revision);

/* Poll one frame. A timeout preserves the acknowledged frame for a retry.
 * The output points inside wire, which must live until the frame is consumed.
 * A transport error disables dequeue until the host reinitializes the core. */
enum nx_d11_pio_result nx_d11_pio_receive(struct nx_d11_pio_rx *rx,
                                       const struct nx_d11_io *io,
                                       uint8_t *wire, size_t capacity,
                                       struct nx_d11_pio_frame *frame);

enum nx_d11_tx_result {
    NX_D11_TX_IDLE, NX_D11_TX_QUEUED, NX_D11_TX_BUSY, NX_D11_TX_COMPLETE,
    NX_D11_TX_INVALID, NX_D11_TX_IO_ERROR,
};

struct nx_d11_tx_status {
    uint16_t cookie, sequence;
    uint8_t attempts, suppression, phy_status;
    bool acked;
};

struct nx_d11_pio_tx {
    uint16_t next_cookie, pending_cookie;
    bool enabled, cck;
};

/* Prepare an empty rev9 410-ABI infrastructure queue while suspended. */
bool nx_d11_pio_tx_enable(struct nx_d11_pio_tx *tx, const struct nx_d11_io *io);

/* Start one unicast transmission. The MAC generates the FCS. After enable,
 * callers may select 1 Mb/s long-preamble CCK instead of 6 Mb/s OFDM. */
enum nx_d11_tx_result nx_d11_pio_tx_send(struct nx_d11_pio_tx *tx, const struct nx_d11_io *io,
                                       unsigned channel, uint16_t antenna, const uint8_t *mpdu, size_t length);

/* Read the matching final status. Intermediate and stale records do not
 * complete a packet. The caller manages how long to wait and resets on I/O error. */
enum nx_d11_tx_result nx_d11_pio_tx_poll(struct nx_d11_pio_tx *tx, const struct nx_d11_io *io,
                                       struct nx_d11_tx_status *status);

#endif
