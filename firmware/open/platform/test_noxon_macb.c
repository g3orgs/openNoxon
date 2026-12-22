#include "noxon_macb.h"

enum model_mode { COMPLETE, TIMEOUT_BEFORE, TIMEOUT_AFTER, READ_ERROR, BAD_CONTROLLER };

struct register_model {
    uint32_t id;
    uint32_t control;
    uint32_t command;
    unsigned control_writes;
    unsigned commands;
    unsigned before;
    unsigned after;
    bool invalid_access;
    enum model_mode mode;
};

static bool read_register(void *context, uintptr_t address, uint32_t *value)
{
    struct register_model *model = context;
    switch (address) {
    case UINT32_C(0xe00170fc):
        *value = model->id;
        return true;
    case UINT32_C(0xe0017000):
        *value = model->control;
        return true;
    case UINT32_C(0xe0017008):
        if (!(model->control & 0x10)) {
            break;
        }
        if (!model->commands) {
            ++model->before;
            *value = model->mode == TIMEOUT_BEFORE ? 0 : 4;
        } else {
            ++model->after;
            *value = model->mode != TIMEOUT_AFTER && model->after == 3 ? 4 : 0;
        }
        return true;
    case UINT32_C(0xe0017034):
        if (model->after != 3 || !(model->control & 0x10)) {
            break;
        }
        *value = (model->command & UINT32_C(0xffff0000)) | UINT32_C(0xa185);
        return model->mode != READ_ERROR;
    default:
        break;
    }
    model->invalid_access = true;
    return false;
}

static bool write_register(void *context, uintptr_t address, uint32_t value)
{
    struct register_model *model = context;
    if (address == UINT32_C(0xe0017000) &&
        (value == UINT32_C(0x10) || value == UINT32_C(0x00))) {
        model->control = value;
        ++model->control_writes;
        return true;
    }
    if (address == UINT32_C(0xe0017034) && (model->control & 0x10) &&
        value == UINT32_C(0x618a0000) && model->before == 1 && !model->commands) {
        model->command = value;
        ++model->commands;
        return true;
    }
    model->invalid_access = true;
    return false;
}

static bool test_case(enum model_mode mode, bool already_enabled)
{
    struct register_model model = {
        .id = UINT32_C(0x00010201),
        .control = already_enabled ? 0x10u : 0,
        .mode = mode,
    };
    const struct nx_macb_io io = {
        .context = &model,
        .read32 = read_register,
        .write32 = write_register,
    };
    const uint32_t initial_control = model.control;
    uint32_t id = 0;
    uint16_t value = UINT16_C(0xbeef);
    if (nx_macb_identify(&io, &id) != NX_MACB_OK || id != model.id ||
        nx_macb_phy_read(&io, 32, 2, 3, &value) != NX_MACB_INVALID ||
        nx_macb_phy_read(&io, 3, 32, 3, &value) != NX_MACB_INVALID ||
        nx_macb_phy_read(&io, 3, 2, 0, &value) != NX_MACB_INVALID ||
        nx_macb_phy_read(&io, 3, 2, NX_MACB_MDIO_POLL_MAX + 1, &value) != NX_MACB_INVALID ||
        model.control_writes || model.commands) {
        return false;
    }
    enum nx_macb_result result = nx_macb_phy_read(&io, 3, 2, 3, &value);
    if (model.invalid_access || model.control != initial_control ||
        model.control_writes != (already_enabled ? 0u : 2u)) {
        return false;
    }
    if (mode == COMPLETE) {
        return result == NX_MACB_OK && value == UINT16_C(0xa185) &&
            model.before == 1 && model.commands == 1 && model.after == 3;
    }
    if (value != UINT16_C(0xbeef)) {
        return false;
    }
    if (mode == TIMEOUT_BEFORE) {
        return result == NX_MACB_MDIO_TIMEOUT &&
            model.before == 3 && !model.commands && !model.after;
    }
    return result == (mode == TIMEOUT_AFTER ? NX_MACB_MDIO_TIMEOUT : NX_MACB_IO_ERROR) &&
        model.before == 1 && model.commands == 1 && model.after == 3;
}

static bool check_tx(void)
{
    struct nx_macb_descriptor tx;
    const uint32_t buffer = UINT32_C(0x60020000);
    if (!nx_macb_tx_prepare(&tx, buffer, 1514, true) ||
        tx.address != buffer || tx.control != UINT32_C(0xc00085ea)) {
        return false;
    }
    return !nx_macb_tx_prepare(&tx, buffer, 13, false) &&
        !nx_macb_tx_prepare(&tx, buffer, NX_MACB_TX_LENGTH_LIMIT + 1, false) &&
        !nx_macb_tx_prepare(&tx, buffer + 1, 1500, false) &&
        !nx_macb_tx_prepare(&tx, UINT32_C(0xfffffffc), 1500, false) &&
        tx.address == buffer && tx.control == UINT32_C(0xc00085ea);
}

static bool check_rx(void)
{
    struct nx_macb_descriptor ring[3];
    for (unsigned i = 0; i < 3; ++i) {
        if (!nx_macb_rx_prepare(&ring[i], UINT32_C(0x60021000) + NX_MACB_RX_BUFFER * i, i == 2)) {
            return false;
        }
    }
    size_t slots = 13, length = 37;
    ring[2].address |= 1;
    ring[2].control = UINT32_C(0x4000);
    if (nx_macb_rx_frame(ring, 3, 2, 256, &slots, &length) != NX_MACB_RX_PENDING ||
        slots != 13 || length != 37) {
        return false;
    }
    ring[0].address |= 1;
    ring[0].control = UINT32_C(0x8000) | 200;
    if (nx_macb_rx_frame(ring, 3, 2, 256, &slots, &length) != NX_MACB_RX_READY ||
        slots != 2 || length != 200) {
        return false;
    }
    if (nx_macb_rx_frame(ring, 3, 2, 199, &slots, &length) != NX_MACB_RX_INVALID ||
        nx_macb_rx_prepare(&ring[1], UINT32_C(0xfffffff0), false) ||
        nx_macb_rx_prepare(&ring[1], UINT32_C(0x60021101), false)) {
        return false;
    }
    ring[0].control = UINT32_C(0x8000) | 257;
    if (nx_macb_rx_frame(ring, 3, 2, 512, &slots, &length) != NX_MACB_RX_INVALID) {
        return false;
    }
    ring[0].control |= UINT32_C(0x4000);
    return nx_macb_rx_frame(ring, 3, 2, 512, &slots, &length) == NX_MACB_RX_INVALID &&
        nx_macb_rx_frame(ring, 3, 3, 512, &slots, &length) == NX_MACB_RX_INVALID &&
        slots == 2 && length == 200;
}

bool probe_macb_test(void)
{
    struct register_model model;
    model.id = UINT32_C(0x000f0000);
    model.control = 4;
    model.command = 0;
    model.control_writes = 0;
    model.commands = 0;
    model.before = 0;
    model.after = 0;
    model.invalid_access = false;
    model.mode = BAD_CONTROLLER;
    const struct nx_macb_io io = {
        .context = &model,
        .read32 = read_register,
        .write32 = write_register,
    };
    uint32_t id = UINT32_C(0xfeedface);
    uint16_t value = UINT16_C(0xdead);
    return nx_macb_identify(&io, &id) == NX_MACB_UNKNOWN_ID &&
        nx_macb_phy_read(&io, 3, 2, 3, &value) == NX_MACB_INVALID &&
        value == UINT16_C(0xdead) && !model.control_writes && !model.commands &&
        id == UINT32_C(0xfeedface) && test_case(COMPLETE, false) && test_case(COMPLETE, true) &&
        test_case(TIMEOUT_BEFORE, false) && test_case(TIMEOUT_AFTER, false) &&
        test_case(READ_ERROR, false) && check_tx() && check_rx();
}

#ifdef NX_MACB_STANDALONE_TEST
#include <stdio.h>

int main(void)
{
    bool ok = probe_macb_test();
    puts(ok ? "MACB identity, bounded MDIO and TX/RX descriptor model OK" : "MACB model failed");
    return ok ? 0 : 1;
}
#endif
