#include "bcm4318_pccard.h"

enum {
    COR = 0x700, ADDRESS0 = 0x72e, ADDRESS1 = 0x730, ADDRESS2 = 0x732, MEMSEG = 0x734,
    COR_FUNCTION = 1u << 0, COR_IRQ = 1u << 2,
    SPROM_CTL = 0x736, SPROM_DATA_LOW = 0x738, SPROM_DATA_HIGH = 0x73a,
    SPROM_ADDR_LOW = 0x73c, SPROM_ADDR_HIGH = 0x73e,
    SPROM_READ = 2, SPROM_DONE = 1u << 3,
    SPROM_ATTEMPTS = 1000, SPROM_POLL_US = 10,
    CHIPCOMMON_ID = 0x000, SSB_IDHIGH = 0xffc, SSB_SEGMENT_BYTES = 0x800,
    SSB_VENDOR_BROADCOM = 0x4243, SSB_CORE_CHIPCOMMON = 0x800, SSB_CORE_D11 = 0x812,
    BCM4318_ID = 0x4318,
};
static const unsigned window_config[] = {ADDRESS0, ADDRESS1, ADDRESS2, MEMSEG};

static uint8_t attribute(const struct nx_bcm4318_pccard *card, unsigned offset)
{
    return (uint8_t)card->read(card->context, true, offset);
}

static uint16_t card_id(const struct nx_bcm4318_pccard *card)
{
    uint8_t low = attribute(card, 0);
    return (uint16_t)(low | (attribute(card, 2) << 8));
}

static bool configure(const struct nx_bcm4318_pccard *card, unsigned offset, uint8_t value)
{
    card->write(card->context, true, offset, value);
    return attribute(card, offset) == value;
}

static void save_window(struct nx_bcm4318_access *access, const struct nx_bcm4318_pccard *card)
{
    access->card = card;
    access->cor = attribute(card, COR);
    for (unsigned i = 0; i < sizeof access->saved; ++i)
        access->saved[i] = attribute(card, window_config[i]);
    access->segment = access->saved[3];
}

bool nx_bcm4318_access_close(struct nx_bcm4318_access *access)
{
    bool restored = true;
    for (unsigned i = 0; i < sizeof access->saved; ++i) {
        if (!configure(access->card, window_config[i], access->saved[i])) restored = false;
    }
    if (!configure(access->card, COR, access->cor)) restored = false;
    access->card = 0;
    return restored;
}

static bool select_core(const struct nx_bcm4318_pccard *card, unsigned index)
{
    /* Select 0x18000000 plus index times 0x1000 through the PC Card's FCR. */
    return configure(card, ADDRESS0, (uint8_t)index) &&
           configure(card, ADDRESS1, 0) && configure(card, ADDRESS2, 0x18);
}

static bool read_core(const struct nx_bcm4318_pccard *card, unsigned offset, uint32_t *value)
{
    if (!configure(card, MEMSEG, offset >= SSB_SEGMENT_BYTES)) return false;
    unsigned window = offset & (SSB_SEGMENT_BYTES - 1);
    uint32_t low = card->read(card->context, false, window);
    uint32_t high = card->read(card->context, false, window + 2);
    *value = low | (high << 16);
    return true;
}

static bool is_core(uint32_t id, unsigned type)
{
    return (id >> 16) == SSB_VENDOR_BROADCOM && ((id & 0x8ff0) >> 4) == type;
}

static enum nx_bcm4318_status identify_cores(const struct nx_bcm4318_pccard *card,
                                            struct nx_bcm4318_probe *probe)
{
    if (!select_core(card, 0) || !read_core(card, SSB_IDHIGH, &probe->core_id[0]) ||
        !is_core(probe->core_id[0], SSB_CORE_CHIPCOMMON) ||
        !read_core(card, CHIPCOMMON_ID, &probe->chip_id) ||
        (uint16_t)probe->chip_id != BCM4318_ID) return NX_BCM4318_SSB_FAILED;

    unsigned count = (probe->chip_id >> 24) & 15u;
    if (!count) return NX_BCM4318_SSB_FAILED;
    probe->core_count = 1;
    unsigned d11 = NX_BCM4318_SSB_CORES;
    for (unsigned index = 1; index < count; ++index) {
        if (!select_core(card, index) || !read_core(card, SSB_IDHIGH, &probe->core_id[index]))
            return NX_BCM4318_SSB_FAILED;
        ++probe->core_count;
        if (is_core(probe->core_id[index], SSB_CORE_D11)) d11 = index;
    }
    if (d11 == NX_BCM4318_SSB_CORES) return NX_BCM4318_D11_MISSING;

    /* The 6921 driver enables the PC Card function after locating D11. */
    if (!select_core(card, d11) ||
        !configure(card, COR, probe->cor | COR_FUNCTION | COR_IRQ))
        return NX_BCM4318_CONFIG_FAILED;
    uint32_t confirm;
    if (!read_core(card, SSB_IDHIGH, &confirm) || confirm != probe->core_id[d11])
        return NX_BCM4318_SSB_FAILED;
    return NX_BCM4318_D11_FOUND;
}

enum nx_bcm4318_status nx_bcm4318_probe_card(const struct nx_bcm4318_pccard *card,
                                           struct nx_bcm4318_probe *probe)
{
    *probe = (struct nx_bcm4318_probe){0};
    probe->card_id = card_id(card);
    if (probe->card_id != BCM4318_ID) return NX_BCM4318_CARD_MISSING;

    struct nx_bcm4318_access access;
    save_window(&access, card);
    probe->cor = access.cor;
    enum nx_bcm4318_status status = identify_cores(card, probe);
    if (!nx_bcm4318_access_close(&access)) status = NX_BCM4318_CONFIG_FAILED;
    return status;
}

static bool sprom_word(const struct nx_bcm4318_pccard *card,
                       void (*delay_us)(void *, unsigned), unsigned index, uint16_t *value)
{
    /* The selector uses a byte address. Only the READ command is issued.
     * The common-memory aperture and both EEPROM data registers are untouched. */
    card->write(card->context, true, SPROM_ADDR_HIGH, index >> 7);
    card->write(card->context, true, SPROM_ADDR_LOW, (index << 1) & 0xff);
    card->write(card->context, true, SPROM_CTL, SPROM_READ);
    for (unsigned attempt = 0; attempt < SPROM_ATTEMPTS; ++attempt) {
        uint8_t status = attribute(card, SPROM_CTL);
        if (status == UINT8_MAX) return false;
        if (status & SPROM_DONE) {
            uint8_t low = attribute(card, SPROM_DATA_LOW);
            *value = (uint16_t)(low | (attribute(card, SPROM_DATA_HIGH) << 8));
            return true;
        }
        delay_us(card->context, SPROM_POLL_US);
    }
    return false;
}

static uint8_t sprom_crc_byte(uint8_t crc, uint8_t value)
{
    /* Reflected SSB CRC-8 polynomial, equivalent to b43-tools' lookup table. */
    crc ^= value;
    for (unsigned bit = 0; bit < 8; ++bit)
        crc = (uint8_t)((crc >> 1) ^ ((crc & 1u) ? 0xabu : 0u));
    return crc;
}

bool nx_bcm4318_read_sprom(const struct nx_bcm4318_pccard *card,
                         void (*delay_us)(void *, unsigned),
                         struct nx_bcm4318_sprom *sprom)
{
    if (!card || !card->read || !card->write || !delay_us || !sprom ||
        card_id(card) != BCM4318_ID) return false;
    struct nx_bcm4318_sprom result = {0};
    uint8_t crc = 0xff;
    const unsigned last = NX_BCM4318_SPROM_WORDS - 1;
    for (unsigned i = 0; i <= last; ++i) {
        uint16_t word;
        if (!sprom_word(card, delay_us, i, &word)) return false;
        result.words[i] = word;
        crc = sprom_crc_byte(crc, (uint8_t)word);
        if (i != last) crc = sprom_crc_byte(crc, (uint8_t)(word >> 8));
    }
    uint16_t trailer = result.words[last];
    if ((uint8_t)(crc ^ 0xffu) != (uint8_t)(trailer >> 8)) return false;
    uint8_t revision = (uint8_t)trailer;
    if (revision == 0x10) revision = 1;
    if (revision < 1 || revision > 3) return false;
    result.revision = revision;
    *sprom = result;
    return true;
}

bool nx_bcm4318_access_open(struct nx_bcm4318_access *access,
                            const struct nx_bcm4318_pccard *card, unsigned core)
{
    if (core >= NX_BCM4318_SSB_CORES) return false;
    save_window(access, card);
    uint32_t id;
    if (!select_core(card, core) || !read_core(card, SSB_IDHIGH, &id) ||
        !is_core(id, SSB_CORE_D11) || !configure(card, COR, access->cor | COR_FUNCTION | COR_IRQ)) {
        nx_bcm4318_access_close(access);
        return false;
    }
    access->segment = 1;
    return true;
}

static bool core_window(struct nx_bcm4318_access *access, unsigned offset, unsigned width)
{
    if (!access->card || offset >= 2 * SSB_SEGMENT_BYTES || (offset & (width - 1))) return false;
    uint8_t segment = offset >= SSB_SEGMENT_BYTES;
    if (segment == access->segment) return true;
    if (!configure(access->card, MEMSEG, segment)) return false;
    access->segment = segment;
    return true;
}

bool nx_bcm4318_read16(void *context, unsigned offset, uint16_t *value)
{
    struct nx_bcm4318_access *access = context;
    if (!core_window(access, offset, 2)) return false;
    *value = access->card->read(access->card->context, false, offset & (SSB_SEGMENT_BYTES - 1));
    return true;
}

bool nx_bcm4318_read32(void *context, unsigned offset, uint32_t *value)
{
    struct nx_bcm4318_access *access = context;
    if (!core_window(access, offset, 4)) return false;
    unsigned window = offset & (SSB_SEGMENT_BYTES - 1);
    uint32_t low = access->card->read(access->card->context, false, window);
    uint32_t high = access->card->read(access->card->context, false, window + 2);
    *value = low | (high << 16);
    return true;
}

bool nx_bcm4318_write16(void *context, unsigned offset, uint16_t value)
{
    struct nx_bcm4318_access *access = context;
    if (!core_window(access, offset, 2)) return false;
    access->card->write(access->card->context, false, offset & (SSB_SEGMENT_BYTES - 1), value);
    return true;
}

bool nx_bcm4318_write32(void *context, unsigned offset, uint32_t value)
{
    struct nx_bcm4318_access *access = context;
    if (!core_window(access, offset, 4)) return false;
    unsigned window = offset & (SSB_SEGMENT_BYTES - 1);
    access->card->write(access->card->context, false, window, (uint16_t)value);
    access->card->write(access->card->context, false, window + 2, (uint16_t)(value >> 16));
    return true;
}

enum {
    IDLOW = 0xff8, TMSLOW = 0xf98, TMSHIGH = 0xf9c, IMSTATE = 0xf90,
    CORE_RESET = 1u, REJECT = 2u, REJECT_23 = 4u,
    CLOCK = 1u << 16, FORCE_CLOCK = 1u << 17,
    PHY_CLOCK = 1u << 18, PHY_RESET = 1u << 19, GMODE = 1u << 29,
    TARGET_BUSY = 4u, TARGET_SERR = 1u, INITIATOR = 0x80,
    INITIATOR_BUSY = 0x01800000, INITIATOR_REJECT = 0x02000000,
    INITIATOR_ERRORS = 0x00060000,
};

static bool drive_core(struct nx_bcm4318_access *access, void (*delay_us)(void *, unsigned),
                       uint32_t flags, unsigned delay)
{
    uint32_t readback;
    if (!nx_bcm4318_write32(access, TMSLOW, flags) ||
        !nx_bcm4318_read32(access, TMSLOW, &readback)) return false;
    delay_us(access, delay);
    return readback != UINT32_MAX;
}

static bool wait_state(struct nx_bcm4318_access *access, void (*delay_us)(void *, unsigned),
                       unsigned reg, uint32_t mask, uint32_t expected)
{
    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        uint32_t value;
        if (!nx_bcm4318_read32(access, reg, &value) || value == UINT32_MAX) return false;
        if ((value & mask) == expected) return true;
        delay_us(access, 10);
    }
    return false;
}

bool nx_bcm4318_d11_disable(struct nx_bcm4318_access *access, void (*delay_us)(void *, unsigned))
{
    uint32_t old, id;
    if (!nx_bcm4318_read32(access, TMSLOW, &old) || old == UINT32_MAX) return false;
    if (old & CORE_RESET) return true;
    if (!nx_bcm4318_read32(access, IDLOW, &id) || id == UINT32_MAX) return false;
    uint32_t reject = (id >> 28) == 1 ? REJECT_23 : REJECT;
    if (old & CLOCK) {
        if (!drive_core(access, delay_us, CLOCK | reject, 1) ||
            !wait_state(access, delay_us, TMSLOW, reject, reject) ||
            !wait_state(access, delay_us, TMSHIGH, TARGET_BUSY, 0)) return false;

        uint32_t initiator;
        if (id & INITIATOR) {
            if (!nx_bcm4318_read32(access, IMSTATE, &initiator) ||
                !nx_bcm4318_write32(access, IMSTATE, initiator | INITIATOR_REJECT))
                return false;
            if (!wait_state(access, delay_us, IMSTATE, INITIATOR_BUSY, 0)) {
                nx_bcm4318_write32(access, IMSTATE, initiator);
                return false;
            }
        }
        bool reset = drive_core(access, delay_us, CLOCK | FORCE_CLOCK | reject | CORE_RESET, 1);
        if ((id & INITIATOR) && !nx_bcm4318_write32(access, IMSTATE, initiator)) return false;
        if (!reset) return false;
    }
    return drive_core(access, delay_us, reject | CORE_RESET, 1);
}

bool nx_bcm4318_d11_enable(struct nx_bcm4318_access *access, void (*delay_us)(void *, unsigned))
{
    const uint32_t clock = CLOCK | GMODE;
    const uint32_t hold_phy = clock | PHY_RESET | PHY_CLOCK;
    uint32_t status;
    if (!nx_bcm4318_d11_disable(access, delay_us) ||
        !drive_core(access, delay_us, hold_phy | CORE_RESET | FORCE_CLOCK, 1) ||
        !nx_bcm4318_read32(access, TMSHIGH, &status) || status == UINT32_MAX) return false;

    if ((status & TARGET_SERR) && !nx_bcm4318_write32(access, TMSHIGH, 0)) return false;
    if (!nx_bcm4318_read32(access, IMSTATE, &status) || status == UINT32_MAX) return false;
    if ((status & INITIATOR_ERRORS) &&
        !nx_bcm4318_write32(access, IMSTATE, status & ~INITIATOR_ERRORS)) return false;
    if (!drive_core(access, delay_us, hold_phy | FORCE_CLOCK, 1) ||
        !drive_core(access, delay_us, hold_phy, 2000)) return false;

    /* Release the G-PHY reset with clocks forced, then resume normal clock gating. */
    return drive_core(access, delay_us, clock | FORCE_CLOCK, 1000) &&
           drive_core(access, delay_us, clock | PHY_CLOCK, 1000) &&
           wait_state(access, delay_us, TMSLOW,
                      CORE_RESET | CLOCK | PHY_CLOCK | PHY_RESET, CLOCK | PHY_CLOCK);
}
