#ifndef OPENNOXON_SETTINGS_NOR_H
#define OPENNOXON_SETTINGS_NOR_H

#include "store.h"

enum {
    NX_STORE_NOR_BANK0 = 0x470000,
    NX_STORE_NOR_BANK1 = 0x480000,
};

struct nx_store_nor_bus {
    void *context;
    uint16_t (*read)(void *context, unsigned byte_offset);
    void (*write)(void *context, unsigned byte_offset, uint16_t value);
    uint32_t (*millis)(void *context);
    void (*service)(void *context);
};

enum nx_store_nor_probe {
    NX_STORE_NOR_PROBE_OK,
    NX_STORE_NOR_PROBE_BAD_BUS,
    NX_STORE_NOR_PROBE_CHIP_ID,
    NX_STORE_NOR_PROBE_CFI,
    NX_STORE_NOR_PROBE_PROTECTION,
};

enum nx_store_nor_protection {
    NX_STORE_NOR_PROTECTION_UNKNOWN,
    NX_STORE_NOR_UNPROTECTED,
    NX_STORE_NOR_PROTECTED,
};

enum nx_store_nor_operation {
    NX_STORE_NOR_PROGRAM,
    NX_STORE_NOR_ERASE,
};

enum nx_store_nor_fault {
    NX_STORE_NOR_FAULT_NONE,
    NX_STORE_NOR_FAULT_BITS,
    NX_STORE_NOR_FAULT_VERIFY,
    NX_STORE_NOR_FAULT_DQ5,
    NX_STORE_NOR_FAULT_DEADLINE,
    NX_STORE_NOR_FAULT_POLL_LIMIT,
};

struct nx_store_nor {
    struct nx_store_nor_bus bus;
    enum nx_store_nor_probe probe;
    enum nx_store_nor_protection protection[2];
    enum nx_store_nor_operation operation;
    enum nx_store_nor_fault fault;
    unsigned fault_offset;
    bool available;
};

/* Call only when the running application's linker and stored image header
 * prove ownership of S71 and S72. All execution and constants, including
 * callbacks, must reside outside of NOR and the bus must be strongly ordered.
 * The probe performs identification and protection queries only. The result
 * and interpreted protection states are set even when opening fails. */
bool nx_store_nor_open(struct nx_store_nor *nor, const struct nx_store_nor_bus *bus,
                       struct nx_store_io *io);

#endif
