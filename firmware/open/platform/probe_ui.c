#include <stdbool.h>

#include "ir_frame.h"
#include "noxon_lcd_bus.h"
#include "noxon_ui.h"
#include "probe_tests.h"
#include "st7565s.h"

volatile unsigned probe_ui_stage;

struct lcd_model {
    const uint8_t *frame;
    unsigned writes;
    unsigned fail_at;
    unsigned backlight;
    bool flipped;
};

static bool lcd_write(void *context, bool data, const uint8_t *bytes, size_t count)
{
    struct lcd_model *model = context;
    unsigned transfer = ++model->writes;
    if (transfer == model->fail_at) {
        return false;
    }
    if (transfer == 1) {
        const uint8_t fixed_head[] = {0x2f, 0xf8, 0x00, 0xa3, 0x26, 0x81, 0x2b};
        if (data || count != 11) {
            return false;
        }
        for (unsigned i = 0; i < sizeof(fixed_head); ++i) {
            if (bytes[i] != fixed_head[i]) {
                return false;
            }
        }
        return bytes[7] == (model->flipped ? 0xc0 : 0xc8) &&
            bytes[8] == (model->flipped ? 0xa1 : 0xa0) &&
            bytes[9] == 0x7f && bytes[10] == 0xaf;
    }

    unsigned page = (transfer - 2) / 2;
    if (data) {
        return transfer % 2 && page < NX_LCD_PAGES && count == NX_LCD_WIDTH &&
            bytes == model->frame + page * NX_LCD_WIDTH;
    }
    return transfer % 2 == 0 && page < NX_LCD_PAGES && count == 3 &&
        bytes[0] == 0x10 && bytes[1] == (model->flipped ? 4 : 0) &&
        bytes[2] == (0xb0u | page);
}

static bool lcd_backlight(void *context, unsigned percent)
{
    struct lcd_model *model = context;
    model->backlight = percent;
    return true;
}

static const char *reference_text(int row)
{
    if (row == 0) {
        return "A~AxxxxxxxxxxxxxxxxxxAAAAA";
    }
    return row == 7 ? "A" : "";
}

struct board_lcd_model {
    unsigned gpio_writes;
    unsigned spi_writes;
    unsigned failure_at;
    unsigned high_light;
    bool a0;
    bool a0_ready;
    bool invalid_spi;
};

static bool board_gpio_write(void *context, uintptr_t address, uint32_t mask)
{
    struct board_lcd_model *model = context;
    unsigned at = model->gpio_writes++;
    const uintptr_t output = UINT32_C(0xffff0404);
    const uintptr_t high = UINT32_C(0xffff0408);
    const uintptr_t low = UINT32_C(0xffff040c);
    if (at < 4) {
        return address == (at % 2 ? low : output) && mask == (at < 2 ? 0x100u : 0x200u);
    }
    if ((address != high && address != low) || model->a0_ready) {
        return false;
    }
    if (mask == 0x200u) {
        model->high_light = address == high;
        return true;
    }
    model->a0_ready = mask == 0x100u;
    model->a0 = address == high;
    return model->a0_ready;
}

static bool board_spi_byte(void *context, uint8_t value)
{
    struct board_lcd_model *model = context;
    const uint8_t expected[] = {0x2f, 0xf8, 0x00, 0xa3, 0x26, 0x81, 0x2b, 0xc8,
                                0xa0, 0x7f, 0xaf, 0xff, 0x7f};
    unsigned at = model->spi_writes++;
    bool ready = model->a0_ready;
    model->a0_ready = false;
    bool valid = ready && at < sizeof(expected) && value == expected[at] &&
        model->a0 == (at >= 11);
    model->invalid_spi |= !valid;
    return valid && model->spi_writes != model->failure_at;
}

static bool check_board_bus(void)
{
    struct board_lcd_model model = {.failure_at = 13};
    struct nx_noxon_lcd_io io = {
        .context = &model,
        .write32 = board_gpio_write,
        .spi0_byte = board_spi_byte,
    };
    struct nx_lcd_bus bus;
    const uint8_t data[] = {0xff, 0x7f, 0x80};
    if (!nx_noxon_lcd_prepare(&io, &bus) || !nx_lcd_init(&bus, false) ||
        model.spi_writes != 11 || bus.write(bus.context, true, data, sizeof(data)) ||
        model.spi_writes != 13 || model.gpio_writes != 17 || model.a0_ready ||
        model.invalid_spi) {
        return false;
    }
    return !nx_lcd_backlight(&bus, 60) && model.gpio_writes == 17 &&
        nx_lcd_backlight(&bus, 100) && model.high_light &&
        nx_lcd_backlight(&bus, 0) && !model.high_light && model.gpio_writes == 19;
}

static bool check_lcd(unsigned brightness)
{
    static uint8_t frame[NX_LCD_BYTES];
    struct lcd_model model = {.frame = frame};
    const struct nx_lcd_bus bus = {
        .context = &model,
        .write = lcd_write,
        .backlight = lcd_backlight,
    };

    nx_lcd_draw_text(frame, reference_text);
    if (frame[0] != 126 || frame[5] != 0 || frame[6] != 8 || frame[13] != 9 ||
        frame[126] != 0 || frame[127] != 0 || frame[128] != 0 ||
        frame[7 * NX_LCD_WIDTH] != 126 || frame[NX_LCD_BYTES - 1] != 0) {
        return false;
    }

    nx_lcd_draw_text(frame, nx_line);
    bool nonempty = false;
    for (unsigned i = 0; i < sizeof(frame); ++i) {
        nonempty |= frame[i] != 0;
    }
    if (!nonempty) {
        return false;
    }
    for (unsigned flipped = 0; flipped < 2; ++flipped) {
        model.flipped = flipped;
        model.writes = 0;
        if (!nx_lcd_init(&bus, flipped) || !nx_lcd_present(&bus, flipped, frame) ||
            model.writes != 17) {
            return false;
        }
    }

    model.writes = 0;
    model.fail_at = 4;
    return check_board_bus() && nx_lcd_init(&bus, true) && !nx_lcd_present(&bus, true, frame) &&
        model.writes == 4 && nx_lcd_backlight(&bus, brightness) &&
        model.backlight == brightness && !nx_lcd_backlight(&bus, 101) &&
        model.backlight == brightness;
}

static bool same_text(const char *left, const char *right)
{
    for (; *left && *left == *right; ++left, ++right) {
    }
    return *left == *right;
}

static int decode_command(uint8_t command)
{
    return nx_ir_key(((uint32_t)(command ^ 255) << 24) | ((uint32_t)command << 16) | 0xf304);
}

static bool check_ir(void)
{
    for (unsigned index = 0; index < 9; ++index) {
        if (decode_command(0x02 + index) != NX_DIGIT_1 + (int)index) {
            return false;
        }
    }
    return decode_command(0x0c) == NX_DIGIT_0 && decode_command(0x1b) == NX_NEXT &&
        decode_command(0x1f) == NX_PREVIOUS &&
        nx_ir_key(0xee10f304) == 0 && nx_ir_key(0xef1004f3) == 0 &&
        nx_ir_key(0xdf20f304) == 0;
}

bool probe_ui_test(void)
{
    probe_ui_stage = 1;
    nx_init();
    if (nx_page() != NX_MENU) {
        return false;
    }

    probe_ui_stage = 2;
    unsigned network = 0;
    unsigned startup_actions = 0;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        int action = nx_poll();
        if (action == NX_NONE) {
            break;
        }
        if (action != NX_SET_VOLUME && action != NX_SET_BRIGHTNESS &&
            action != NX_APPLY_NETWORK) {
            return false;
        }
        startup_actions |= 1u << action;
        if (action == NX_APPLY_NETWORK) {
            network = nx_action_id();
        }
    }
    const unsigned expected_startup = (1u << NX_SET_VOLUME) |
        (1u << NX_SET_BRIGHTNESS) | (1u << NX_APPLY_NETWORK);
    if (!network || startup_actions != expected_startup || nx_poll() != NX_NONE) {
        return false;
    }
    nx_network_result_for(network, NX_NET_UP, "192.0.2.1");

    probe_ui_stage = 3;
    if (!check_ir()) {
        return false;
    }
    nx_key(decode_command(0x14));
    nx_key(decode_command(0x13));
    if (nx_page() != NX_STATIONS || nx_selected() != 0) {
        return false;
    }
    nx_key(decode_command(0x12));
    if (nx_page() != NX_NOW_PLAYING || nx_poll() != NX_OPEN_STREAM ||
        nx_player_status() != NX_OPENING ||
        !same_text(nx_action_url(), "http://ice1.somafm.com/groovesalad-128-mp3")) {
        return false;
    }

    probe_ui_stage = 4;
    unsigned playback = nx_action_id();
    if (!playback) {
        return false;
    }
    nx_player_result_for(playback, NX_PLAYING);
    if (nx_player_status() != NX_PLAYING) {
        return false;
    }

    probe_ui_stage = 5;
    if (!check_lcd(nx_brightness())) {
        return false;
    }

    probe_ui_stage = 6;
    nx_key(decode_command(0x15));
    if (nx_poll() != NX_STOP_STREAM) {
        return false;
    }
    unsigned stop = nx_action_id();
    if (!stop || stop == playback) {
        return false;
    }
    nx_player_result_for(stop, NX_STOPPED);
    nx_player_result_for(playback, NX_PLAYING);
    if (nx_player_status() != NX_STOPPED || nx_poll() != NX_NONE) {
        return false;
    }

    probe_ui_stage = 7;
    return true;
}
