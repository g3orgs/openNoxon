#ifndef OPENNOXON_BCM4318_D11_H
#define OPENNOXON_BCM4318_D11_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Offsets are bytes relative to the selected D11 core. The bus adapter
 * handles the low/high halfword cycles of a 32-bit transfer. */
struct nx_d11_io {
    void *context;
    bool (*read16)(void *context, unsigned offset, uint16_t *value);
    bool (*read32)(void *context, unsigned offset, uint32_t *value);
    bool (*write16)(void *context, unsigned offset, uint16_t value);
    bool (*write32)(void *context, unsigned offset, uint32_t value);
    void (*delay_us)(void *context, unsigned us);
};

struct nx_d11_version {
    uint16_t revision, patch, date, time;
};

/* Only use trusted, immutable build assets. These checks cover b43 file
 * structure and D11 register bounds, not firmware identity. */
bool nx_d11_validate_ucode(const uint8_t *ucode, size_t size);
bool nx_d11_validate_initvals(const uint8_t *data, size_t size);

/* Start from a freshly reset, clocked BCM4318 D11 rev 9 core. On success
 * the PSM is running with the MAC suspended. Check the version before
 * applying the base and band initvals, in that order. Reset on I/O error. */
bool nx_d11_start(const struct nx_d11_io *io, const uint8_t *ucode, size_t size);
bool nx_d11_version(const struct nx_d11_io *io, struct nx_d11_version *version);
bool nx_d11_initvals(const struct nx_d11_io *io, const uint8_t *data, size_t size);

#endif
