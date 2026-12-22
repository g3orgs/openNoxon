#ifndef OPENNOXON_BCM4318_PCCARD_H
#define OPENNOXON_BCM4318_PCCARD_H

#include <stdbool.h>
#include <stdint.h>

enum { NX_BCM4318_SSB_CORES = 16, NX_BCM4318_SPROM_WORDS = 64 };

struct nx_bcm4318_pccard {
    void *context;
    uint16_t (*read)(void *context, bool attribute, unsigned offset);
    void (*write)(void *context, bool attribute, unsigned offset, uint16_t value);
};

enum nx_bcm4318_status {
    NX_BCM4318_CARD_MISSING, NX_BCM4318_CONFIG_FAILED,
    NX_BCM4318_SSB_FAILED, NX_BCM4318_D11_MISSING, NX_BCM4318_D11_FOUND,
};

struct nx_bcm4318_probe {
    uint16_t card_id;
    uint8_t cor;
    uint32_t chip_id;
    unsigned core_count;
    uint32_t core_id[NX_BCM4318_SSB_CORES];
};

struct nx_bcm4318_access {
    const struct nx_bcm4318_pccard *card;
    uint8_t saved[4], cor, segment;
};

struct nx_bcm4318_sprom {
    uint16_t words[NX_BCM4318_SPROM_WORDS];
    uint8_t revision;
};

/* Identify the card and the Sonics cores; restore its window and COR afterward. */
enum nx_bcm4318_status nx_bcm4318_probe_card(const struct nx_bcm4318_pccard *card,
                                           struct nx_bcm4318_probe *probe);

/* Read and verify the 64-word SPROM without changing COR or the SSB window.
 * The caller owns the card aperture. The delay callback gets card->context.
 * On success words are host-endian and revision 0x10 is normalized to 1.
 * The result remains untouched on failure. */
bool nx_bcm4318_read_sprom(const struct nx_bcm4318_pccard *card,
                         void (*delay_us)(void *, unsigned),
                         struct nx_bcm4318_sprom *sprom);

/* A single event loop owns the aperture between open and close. */
bool nx_bcm4318_access_open(struct nx_bcm4318_access *access,
                            const struct nx_bcm4318_pccard *card, unsigned core);
bool nx_bcm4318_access_close(struct nx_bcm4318_access *access);
bool nx_bcm4318_read16(void *context, unsigned offset, uint16_t *value);
bool nx_bcm4318_read32(void *context, unsigned offset, uint32_t *value);
bool nx_bcm4318_write16(void *context, unsigned offset, uint16_t value);
bool nx_bcm4318_write32(void *context, unsigned offset, uint32_t value);
bool nx_bcm4318_d11_enable(struct nx_bcm4318_access *access, void (*delay_us)(void *, unsigned));
bool nx_bcm4318_d11_disable(struct nx_bcm4318_access *access, void (*delay_us)(void *, unsigned));

#endif
