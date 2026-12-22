#include "board.h"
#include "board_eth.h"
#ifdef NX_BOARD_AUDIO
#include "av_test.h"
#endif
#ifdef NX_BOARD_KEYS
#include "board_keys.h"
#endif

enum { UART_STATUS = 0x2c, UART_DATA = 0x30, UART_RX_EMPTY = 2,
       UART_TX_FULL = 16, UART_POLL_LIMIT = 65536 };
static volatile uint32_t *const uart = (volatile uint32_t *)UINT32_C(0xe0002000);
static struct nx_board board;
static uint32_t random_state;
static bool peripherals_ready;

/* Also called at bounded points inside libmad. Only service hardware here. */
void nx_board_service(void)
{
    if (!peripherals_ready) return;
#ifdef NX_BOARD_AUDIO
    nx_board_audio_poll();
    nx_av_test_realtime();
#endif
#ifdef NX_BOARD_KEYS
    nx_keys_sample();
#endif
}
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
static bool defer_log;
static char log_ring[8192];
static unsigned log_head, log_tail;
static uint32_t dropped;

uint32_t nx_board_log_dropped(void) { return dropped; }
bool nx_board_log_idle(void) { return log_head == log_tail; }

/* After startup, long menu dumps must not hold up the audio FIFO. */
void nx_board_flush_log(void)
{
    defer_log = true;
    for (unsigned i = 0; i < 16 && log_tail != log_head; ++i) {
        if (uart[UART_STATUS / 4] & UART_TX_FULL) break;
        uart[UART_DATA / 4] = (uint8_t)log_ring[log_tail++ % sizeof log_ring];
    }
}
#endif

#ifdef NX_BOARD_LCD_SELECT
const struct nx_lcd_bus *nx_board_lcd_init(void);
#endif

const struct nx_board *nx_board_init(void)
{
#ifdef NX_BOARD_LCD_SELECT
    nx_board_log("LCD SPI0 probe\r\n");
    board.lcd = nx_board_lcd_init();
    nx_board_log(board.lcd ? "LCD SPI0 ready\r\n" : "LCD SPI0 timeout\r\n");
#endif
    board.ethernet = nx_board_eth_init(board.mac);
#ifdef NX_BOARD_AUDIO
    if (board.ethernet) board.audio = nx_board_audio_init();
    nx_board_log("AV driver standby\r\n");
#endif
#ifdef NX_BOARD_KEYS
    if (nx_board_clock_init()) nx_keys_init();
#endif
    random_state = UINT32_C(0x5e488af1);
    for (unsigned i = 0; i < sizeof board.mac; ++i) {
        random_state = (random_state ^ board.mac[i]) * UINT32_C(16777619);
    }
    peripherals_ready = true;
    return &board;
}

uint32_t nx_board_random(void *context)
{
    uint32_t state = random_state ^ nx_board_millis(context);
    if (!state) state = 1;
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    random_state = state;
    return state;
}

int nx_board_read_char(void)
{
    if (uart[UART_STATUS / 4] & UART_RX_EMPTY) return -1;
    return (uint8_t)uart[UART_DATA / 4];
}

void nx_board_log(const char *text)
{
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
    if (defer_log) {
        while (*text && log_head - log_tail < sizeof log_ring)
            log_ring[log_head++ % sizeof log_ring] = *text++;
        if (*text) ++dropped;
        nx_board_flush_log();
        return;
    }
#endif
    for (; *text; ++text) {
        unsigned polls = 0;
        while (uart[UART_STATUS / 4] & UART_TX_FULL) {
            if (++polls == UART_POLL_LIMIT) return;
        }
        uart[UART_DATA / 4] = (uint8_t)*text;
    }
}
