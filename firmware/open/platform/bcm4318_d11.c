#include "bcm4318_d11.h"

/* BCM4318 G-PHY, D11 rev 9. Register and file conventions from Linux
 * b43/b43.h and the chip initialization sequence in b43/main.c. */
enum {
    MACCTL = 0x120, IRQ_REASON = 0x128,
    MAC_ENABLED = 1, PSM_RUN = 2, PSM_JUMP_ZERO = 4, MAC_SUSPENDED = 1,
    SHM_CONTROL = 0x160, SHM_DATA = 0x164,
    SHM_SHARED = 0x00010000, SHM_SCRATCH = 0x00020000, UCODE_INCREMENT = 0x01000000,
    FW_HEADER = 8, MAX_UCODE = 16384, MAX_INITVALS = 512
};
/* G mode, infrastructure, IHR and SHM access. Keep the MAC disabled. */
static const uint32_t mac_base = UINT32_C(0x80020500);

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)((p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)be16(p) << 16) | be16(p + 2);
}

static bool header(const uint8_t *p, size_t size, uint8_t type)
{
    return p && size > FW_HEADER && p[0] == type && p[1] == 1 && !p[2] && !p[3];
}

bool nx_d11_validate_ucode(const uint8_t *ucode, size_t size)
{
    /* Each instruction is encoded as two big-endian words. */
    return header(ucode, size, 'u') && size - FW_HEADER <= MAX_UCODE &&
           (size - FW_HEADER) % 8 == 0 && be32(ucode + 4) == size - FW_HEADER;
}

static bool init_table(const struct nx_d11_io *io, const uint8_t *data, size_t size)
{
    if (!header(data, size, 'i')) return false;
    uint32_t count = be32(data + 4);
    if (!count || count > MAX_INITVALS) return false;
    size_t pos = FW_HEADER;
    while (count--) {
        if (size - pos < 2) return false;
        uint16_t tag = be16(data + pos);
        unsigned offset = tag & 0x7fff;
        unsigned width = (tag & 0x8000) ? 4 : 2;
        pos += 2;
        /* OpenFWWF tables use D11 registers in the low PC Card segment.
         * Never let a table change MAC enable or the SSB core state. */
        if (size - pos < width || (offset & (width - 1)) ||
            offset < 0x100 || offset >= 0x800 || (offset & ~3u) == MACCTL)
            return false;
        if (io) {
            bool ok = width == 4 ? io->write32(io->context, offset, be32(data + pos))
                                 : io->write16(io->context, offset, be16(data + pos));
            if (!ok) return false;
        }
        pos += width;
    }
    return pos == size;
}

bool nx_d11_validate_initvals(const uint8_t *data, size_t size)
{
    return init_table(NULL, data, size);
}

bool nx_d11_initvals(const struct nx_d11_io *io, const uint8_t *data, size_t size)
{
    /* Validate the full table before touching the first register. */
    return io && io->write16 && io->write32 && nx_d11_validate_initvals(data, size) &&
           init_table(io, data, size);
}

static bool clear_psm_memory(const struct nx_d11_io *io)
{
    void *ctx = io->context;
    for (unsigned i = 0; i < 64; ++i) {
        if (!io->write32(ctx, SHM_CONTROL, SHM_SCRATCH | i) ||
            !io->write16(ctx, SHM_DATA, 0)) return false;
    }
    /* Shared memory uses a word selector and two separate halfword ports. */
    for (unsigned i = 0; i < 4096; i += 2) {
        if (!io->write32(ctx, SHM_CONTROL, SHM_SHARED | (i >> 2)) ||
            !io->write16(ctx, SHM_DATA + (i & 2), 0)) return false;
    }
    return true;
}

bool nx_d11_start(const struct nx_d11_io *io, const uint8_t *ucode, size_t size)
{
    if (!io || !io->write32 || !io->read32 || !io->write16 || !io->delay_us ||
        !nx_d11_validate_ucode(ucode, size)) return false;
    void *ctx = io->context;
    uint32_t ctl;
    if (!io->write32(ctx, MACCTL, mac_base) || !io->read32(ctx, MACCTL, &ctl) ||
        (ctl & (MAC_ENABLED | PSM_RUN)) || (ctl & mac_base) != mac_base ||
        !io->write32(ctx, MACCTL, ctl | PSM_JUMP_ZERO) ||
        !clear_psm_memory(io) || !io->write32(ctx, SHM_CONTROL, UCODE_INCREMENT))
        return false;
    for (size_t pos = FW_HEADER; pos < size; pos += 4) {
        if (!io->write32(ctx, SHM_DATA, be32(ucode + pos))) return false;
        io->delay_us(ctx, 10);
    }
    if (!io->write32(ctx, IRQ_REASON, UINT32_MAX)) return false;
    if (io->write32(ctx, MACCTL, (ctl & ~PSM_JUMP_ZERO) | PSM_RUN)) {
        for (unsigned attempt = 0; attempt < 20; ++attempt) {
            uint32_t irq;
            if (attempt) io->delay_us(ctx, 50000);
            if (!io->read32(ctx, IRQ_REASON, &irq) || irq == UINT32_MAX) break;
            if (irq == MAC_SUSPENDED) {
                if (io->read32(ctx, IRQ_REASON, &irq) && irq == MAC_SUSPENDED) return true;
                break;
            }
        }
    }
    /* A failed run write can have completed its low half on PC Card. */
    io->write32(ctx, MACCTL, mac_base | PSM_JUMP_ZERO);
    return false;
}

bool nx_d11_version(const struct nx_d11_io *io, struct nx_d11_version *version)
{
    if (!io || !io->write32 || !io->read16 || !version) return false;
    uint16_t words[4];
    for (unsigned i = 0; i < 4; ++i) {
        if (!io->write32(io->context, SHM_CONTROL, SHM_SHARED | (i >> 1)) ||
            !io->read16(io->context, SHM_DATA + ((i & 1) << 1), &words[i])) return false;
    }
    *version = (struct nx_d11_version){words[0], words[1], words[2], words[3]};
    return true;
}
