#ifndef OPENNOXON_JOURNAL_H
#define OPENNOXON_JOURNAL_H
#include <stddef.h>
#include <stdint.h>

enum { NX_JOURNAL_SIZE = 256, NX_JOURNAL_PAYLOAD = 192, NX_JOURNAL_COMMIT = 252 };

/* Build a slot. The platform erases the older slot, writes [0, NX_JOURNAL_COMMIT),
 * reads it back and writes the four-byte commit marker only on a match.
 * The other slot stays intact throughout the transaction. */
void nx_journal_prepare(uint8_t slot[NX_JOURNAL_SIZE], uint32_t generation,
                        const uint8_t payload[NX_JOURNAL_PAYLOAD]);

/* Choose the newer valid slot. Returns -1 if neither validates, 0 or 1 otherwise.
 * Neither input slot changes. */
int nx_journal_select(const uint8_t a[NX_JOURNAL_SIZE],
                      const uint8_t b[NX_JOURNAL_SIZE], uint32_t *generation,
                      uint8_t payload[NX_JOURNAL_PAYLOAD]);

#endif
