#include "ir_frame.h"
#include "../ui/noxon_ui.h"

int nx_ir_key(uint32_t frame)
{
    unsigned command = (frame >> 16) & 255;
    unsigned complement = frame >> 24;
    if ((frame & 0xffff) != 0xf304 || (command ^ complement) != 255) {
        return 0;
    }

    static const unsigned char keys[] = {
        [0x01] = NXK_POWER, [0x02] = NX_DIGIT_1, [0x03] = NX_DIGIT_2, [0x04] = NX_DIGIT_3,
        [0x05] = NX_DIGIT_4, [0x06] = NX_DIGIT_5, [0x07] = NX_DIGIT_6,
        [0x08] = NX_DIGIT_7, [0x09] = NX_DIGIT_8, [0x0a] = NX_DIGIT_9,
        [0x0c] = NX_DIGIT_0, [0x0e] = NX_FAVORITE_REMOVE, [0x0f] = NX_FAVORITE_TOGGLE,
        [0x10] = NX_UP, [0x11] = NX_LEFT, [0x12] = NX_PLAY,
        [0x13] = NX_RIGHT, [0x14] = NX_DOWN, [0x15] = NX_STOP,
        [0x16] = NX_PRESET_SAVE, [0x17] = NX_PLAYER_KEY,
        [0x18] = NX_STATIONS_KEY, [0x19] = NX_SETTINGS_KEY, [0x1a] = NX_FAVORITES_KEY,
        [0x1b] = NX_NEXT, [0x1c] = NX_VOL_UP, [0x1d] = NX_MUTE,
        [0x1e] = NX_VOL_DOWN, [0x1f] = NX_PREVIOUS, [0x4c] = NX_INFO_KEY,
    };
    return command < sizeof(keys) ? keys[command] : 0;
}
