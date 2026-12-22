#ifndef OPENNOXON_SETTINGS_STORE_H
#define OPENNOXON_SETTINGS_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    NX_STORE_SECTOR_SIZE = 0x10000,
    NX_STORE_PAYLOAD_MAX = 4096,
};

struct nx_store_io {
    void *context;
    bool (*read)(void *context, unsigned bank, size_t offset, void *bytes, size_t size);
    bool (*program)(void *context, unsigned bank, size_t offset, const void *bytes, size_t size);
    bool (*erase)(void *context, unsigned bank);
};

enum nx_store_result {
    NX_STORE_OK,
    NX_STORE_EMPTY,
    NX_STORE_INVALID,
    NX_STORE_TOO_SMALL,
    NX_STORE_IO_ERROR,
};

/* Banks 0 and 1 must be separate, exclusively owned 64 KiB erase sectors.
 * The backend completes each operation before returning, supports aligned
 * x16 programs and reports success only after returning to read-array mode.
 * The caller serializes access and handles delays, private data and retries.
 * A failed save can be retried after the backend recovers. Existing
 * NXS1 records retain their original 2080-byte slot positions. Records
 * larger than 2048 bytes occupy two slots with one final commit. */
enum nx_store_result nx_store_save(const struct nx_store_io *io, const void *bytes, size_t size);

/* On NX_STORE_TOO_SMALL, size is the number of bytes needed. On empty
 * media the caller should use defaults. Payload contents are opaque. */
enum nx_store_result nx_store_load(const struct nx_store_io *io, void *bytes,
                                  size_t capacity, size_t *size);

#endif
