#include "board.h"
#include "board_eth.h"
#include "../network/test_lan_peer.h"
#include "../network/link.h"
#include "../platform/lcd_view.h"
#include "../ui/noxon_ui.h"
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>

void nx_standalone_main(void);

enum test_stage {
    WAIT_DHCP, WAIT_FOR_SPLASH_END, SELECT_STATION, PLAY_FIRST, WAIT_FOR_EOF,
    PLAY_AGAIN, WAIT_TO_STOP, CHECK_STOP, WAIT_FOR_SAVER, WAIT_FOR_ALARM_FRAME
};

static jmp_buf done;
static enum test_stage stage;
static uint32_t clock_ms;
static uint32_t rng = 0x37591a78;
static unsigned lcd_page, lcd_frames, backlight, starts, stops, samples, first_samples;
static uint32_t splash_complete_at, splash_replaced_at;
static unsigned sink_started_at, draining_at, stopped_at, nonzero_samples;
static unsigned opening, playing;
static unsigned clock_frames;
static uint32_t alarm_at, lcd_failed_at;
static int peak;
static bool sink_active, lan_peer_ready;
static uint8_t lcd_pixels[NX_LCD_BYTES], station_pixels[NX_LCD_BYTES];
static uint8_t mp3_fixture[32 * 1024];
static size_t mp3_size, log_size;
static char log_lines[1024];

static bool lcd_write(void *unused, bool data, const uint8_t *bytes, size_t count)
{
    (void)unused;
    if (!data) {
        assert(count == 3 && bytes[0] == 0x10 && bytes[1] == 0);
        assert(bytes[2] == (0xb0u | lcd_page));
    } else {
        assert(count == NX_LCD_WIDTH);
        if (stage == WAIT_FOR_ALARM_FRAME && !lcd_page && !lcd_failed_at &&
            !strcmp(nx_clock_time(), "08:15")) {
            assert(nx_player_status() == NX_OPENING);
            assert(lcd_frames == clock_frames);
            lcd_failed_at = clock_ms;
            return false; /* The panel still holds the previous minute. */
        }
        memcpy(lcd_pixels + lcd_page * NX_LCD_WIDTH, bytes, count);
        if (!lcd_frames) ++clock_ms; /* Model time spent transferring the logo. */
        if (++lcd_page == NX_LCD_PAGES) {
            lcd_page = 0;
            ++lcd_frames;
            if (lcd_frames == 1) splash_complete_at = clock_ms;
            else if (lcd_frames == 2) splash_replaced_at = clock_ms;
        }
    }
    return true;
}

static bool lcd_light(void *unused, unsigned percent)
{
    (void)unused;
    backlight = percent;
    return true;
}

static int sink_start(void *unused, unsigned rate)
{
    (void)unused;
    assert(!sink_active && rate == 44100);
    sink_active = true;
    sink_started_at = clock_ms;
    draining_at = 0;
    ++starts;
    return 1;
}

static int sink_writable(void *unused)
{
    (void)unused;
    assert(sink_active);
    return clock_ms - sink_started_at < 90 ? 0 : 173;
}

static int sink_write(void *unused, const int16_t *pcm, unsigned frames)
{
    (void)unused;
    assert(sink_active && frames && frames <= 173);
    for (unsigned i = 0; i < frames; ++i) {
        int sample = pcm[2 * i];
        assert(sample == pcm[2 * i + 1]);
        if (sample) ++nonzero_samples;
        if (sample < 0) sample = -sample;
        if (sample > peak) peak = sample;
    }
    samples += frames;
    return 1;
}

static int sink_drained(void *unused)
{
    (void)unused;
    assert(sink_active);
    if (!draining_at) draining_at = clock_ms;
    return clock_ms - draining_at >= 30;
}

static void sink_stop(void *unused)
{
    (void)unused;
    assert(sink_active);
    sink_active = false;
    stopped_at = clock_ms;
    ++stops;
}

const struct nx_board *nx_board_init(void)
{
    static const struct nx_lcd_bus lcd = {.write = lcd_write, .backlight = lcd_light};
    static const struct nx_audio_sink audio = {
        .start = sink_start, .writable = sink_writable, .write = sink_write,
        .drained = sink_drained, .stop = sink_stop
    };
    static struct nx_board board = {.ethernet = true, .lcd = &lcd, .audio = &audio};
    memcpy(board.mac, nx_test_lan_mac, sizeof board.mac);
    return &board;
}

bool nx_board_clock_init(void)
{
    return true;
}

uint32_t nx_board_millis(void *unused)
{
    (void)unused;
    return clock_ms;
}

uint32_t nx_board_random(void *unused)
{
    (void)unused;
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

bool nx_board_link(void)
{
    return true;
}

static uint8_t clock_reply[128];
static size_t clock_reply_size;

int nx_board_transmit(void *unused, const uint8_t *bytes, size_t size)
{
    (void)unused;
    struct nx_udp_packet packet;
    if (nx_udp_parse(bytes, size, &packet) && packet.destination.port == 123) {
        assert(packet.payload_size == 48 && !clock_reply_size);
        uint8_t response[48] = {0x24, 2};
        memcpy(response + 24, packet.payload + 40, 8);
        uint32_t timestamp = UINT32_C(2208988800) + UINT32_C(1780000000); /* May, 20:26 UTC */
        for (unsigned i = 0; i < 4; ++i) response[40+i] = (uint8_t)(timestamp >> (24 - 8*i));
        struct nx_udp_packet reply = {
            .source = packet.destination, .destination = packet.source, .ttl = 64,
            .payload = response, .payload_size = sizeof response
        };
        clock_reply_size = nx_udp_build(clock_reply, sizeof clock_reply, &reply);
        assert(clock_reply_size);
        return 1;
    }
    return nx_test_lan_transmit(NULL, bytes, size);
}

int nx_board_receive(uint8_t *bytes, size_t capacity)
{
    /* No new stream event or user input may trigger the retry. */
    if (stage == WAIT_FOR_ALARM_FRAME && clock_ms >= alarm_at) return 0;
    if (clock_reply_size) {
        assert(clock_reply_size <= capacity);
        memcpy(bytes, clock_reply, clock_reply_size);
        int size = (int)clock_reply_size;
        clock_reply_size = 0;
        return size;
    }
    return nx_test_lan_receive(bytes, capacity);
}

void nx_board_log(const char *text)
{
    size_t size = strlen(text);
    assert(size < sizeof log_lines - log_size);
    memcpy(log_lines + log_size, text, size + 1);
    log_size += size;
}

int nx_board_read_char(void)
{
    if (!lan_peer_ready) {
        nx_test_lan_start(80, mp3_fixture, mp3_size);
        assert(nx_page() == NX_MENU && nx_network_mode() == NX_LAN && nx_dhcp());
        assert(strstr(nx_line(1), "Alarme") && strstr(nx_line(2), "Internetradio"));
        uint8_t logo[NX_LCD_BYTES];
        nx_lcd_draw_logo(logo);
        assert(lcd_frames == 1 && backlight == 60);
        assert(!memcmp(logo, lcd_pixels, sizeof logo));
        lan_peer_ready = true;
    }

    clock_ms += 5;
    assert(clock_ms < (alarm_at ? alarm_at + 1000 : 11000));
    if (clock_ms - splash_complete_at < 3000) assert(lcd_frames == 1);
    int player = nx_player_status();
    assert(player != NX_PLAY_ERROR && player != NX_OUTPUT_ERROR);
    switch (stage) {
    case WAIT_DHCP:
        if (nx_network_status() != NX_NET_UP) break;
        assert(strcmp(nx_current_ip(), "192.0.2.42") == 0);
        assert(!strstr(nx_line(6), "192.0.2.42"));
        assert(nx_test_lan_stats.discoveries == 2 && nx_test_lan_stats.dhcp_requests == 1);
        assert(clock_ms - splash_complete_at < 3000);
        stage = WAIT_FOR_SPLASH_END;
        return 't';
    case WAIT_FOR_SPLASH_END:
        assert(nx_page() == NX_STATIONS);
        if (lcd_frames == 1) break;
        assert(lcd_frames == 2 && splash_replaced_at - splash_complete_at == 3000);
        memcpy(station_pixels, lcd_pixels, sizeof station_pixels);
        stage = SELECT_STATION;
        break;
    case SELECT_STATION:
        assert(nx_page() == NX_STATIONS);
        if (nx_selected() < 5) return 's';
        assert(strstr(nx_line(5), "Sunshine Live"));
        stage = PLAY_FIRST;
        return 'p';
    case PLAY_FIRST:
        assert(nx_page() == NX_NOW_PLAYING && strstr(nx_line(1), "Sunshine Live"));
        if (player == NX_OPENING) ++opening;
        if (player != NX_PLAYING) break;
        assert(opening && sink_active && samples && starts == 1);
        assert(strstr(nx_line(2), "Wiedergabe"));
        assert(memcmp(station_pixels, lcd_pixels, sizeof station_pixels) != 0);
        ++playing;
        stage = WAIT_FOR_EOF;
        break;
    case WAIT_FOR_EOF:
        if (player != NX_STOPPED) break;
        assert(starts == 1 && stops == 1 && !sink_active);
        assert(samples >= 40000 && samples <= 60000 && nonzero_samples > 10000);
        assert(peak > 0 && peak <= 64);
        first_samples = samples;
        stage = PLAY_AGAIN;
        return 'p';
    case PLAY_AGAIN:
        if (player == NX_PLAYING) {
            assert(starts == 2 && stops == 1);
            ++playing;
            stage = WAIT_TO_STOP;
        }
        break;
    case WAIT_TO_STOP:
        if (samples - first_samples < 3000) break;
        assert(samples - first_samples < 40000 && sink_active);
        stage = CHECK_STOP;
        return 'x';
    case CHECK_STOP: {
        assert(player == NX_STOPPED && stops == 2 && !sink_active);
        if (clock_ms - stopped_at < 300) break;
        assert(nx_network_status() == NX_NET_UP && playing == 2);
        assert(nx_test_lan_stats.dns_requests == 2 && nx_test_lan_stats.http_requests == 4);
        assert(nx_clock_synced() && !strcmp(nx_clock_time(), "22:26"));
        assert(strstr(log_lines, "NTP sync 22:26"));
        const char request[] = "GET /live/mp3-192 HTTP/1.0\r\nHost: stream.sunshine-live.de\r\n";
        assert(strncmp(nx_test_lan_stats.first_request, request, sizeof request - 1) == 0);
        assert(strstr(log_lines, "openNoxon standalone: GUI ready"));
        assert(strstr(log_lines, "LAN DHCP DISCOVER\r\nLAN DHCP OFFER\r\n"
                                 "LAN DHCP REQUEST\r\nLAN DHCP ACK\r\nLAN IPv4 192.0.2.42"));
        assert(strstr(log_lines, "MP3 PCM output"));
        assert(strstr(log_lines, "LAN HTTP redirect"));
        assert(strstr(log_lines, "MP3 HTTP data"));
        struct nx_clock_config clock = *nx_clock_config();
        clock.offset = clock.dst = 0;
        const struct nx_alarm alarm = {
            .station = 5, .enabled = 1, .minute = 8 * 60 + 15,
            .volume = 40, .brightness = 60,
        };
        uint32_t day = UINT32_C(1780000000) / 86400 * 86400;
        assert(nx_clock_configure(&clock, "08:14"));
        assert(nx_clock_sync(day + (8 * 60 + 14) * 60 + 58));
        assert(nx_alarm_configure(1, &alarm));
        assert(nx_set_saver_seconds(1));
        alarm_at = clock_ms - 5 + 2000;
        stage = WAIT_FOR_SAVER;
        break;
    }
    case WAIT_FOR_SAVER: {
        if (nx_page() != NX_CLOCK_INFO) break;
        uint8_t expected[NX_LCD_BYTES];
        nx_lcd_draw_ui_time(expected, nx_local_line, "08:14");
        if (memcmp(expected, lcd_pixels, sizeof expected)) break;
        clock_frames = lcd_frames;
        stage = WAIT_FOR_ALARM_FRAME;
        break;
    }
    case WAIT_FOR_ALARM_FRAME: {
        if (!lcd_failed_at) break;
        assert(nx_page() == NX_CLOCK_INFO && !strcmp(nx_clock_time(), "08:15"));
        assert(clock_ms - lcd_failed_at < 250 && "LCD must retry before the next minute");
        if (lcd_frames == clock_frames) break;
        assert(clock_ms - lcd_failed_at >= 50);
        uint8_t expected[NX_LCD_BYTES];
        nx_lcd_draw_ui_time(expected, nx_local_line, "08:15");
        assert(!memcmp(expected, lcd_pixels, sizeof expected));
        longjmp(done, 1);
    }
    }
    return -1;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *fixture = fopen(argv[1], "rb");
    assert(fixture);
    mp3_size = fread(mp3_fixture, 1, sizeof mp3_fixture, fixture);
    assert(mp3_size && mp3_size < sizeof mp3_fixture && feof(fixture));
    assert(fclose(fixture) == 0);

    if (setjmp(done) == 0) {
        nx_standalone_main();
        assert(!"The radio main loop exited unexpectedly");
    }
    nx_test_lan_close();
    printf("openNoxon host radio: 3 s splash with DHCP and UART, redirected MP3, %u PCM frames, replay, Stop and alarm LCD retry OK\n",
           first_samples);
    return 0;
}
