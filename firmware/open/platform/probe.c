#include <stdbool.h>
#include <stdint.h>

#ifdef PROBE_TEST_UI
#include "probe_tests.h"
bool nx_device_selftest(void);
bool probe_macb_test(void);
#endif

enum {
    UART_TX_STATUS = 0x2c,
    UART_TX_DATA = 0x30,
    UART_FIFO_FULL = 1u << 4,
    UART_POLL_LIMIT = 65536,
    STARTUP_COOKIE = 0x4f4e5801,
};

enum probe_result {
    PROBE_COMPLETE = 1,
    PROBE_BAD_MEMORY,
    PROBE_UART_TIMEOUT,
    PROBE_TEST_ERROR,
};

static volatile uint32_t startup_cookie = STARTUP_COOKIE;
volatile uint32_t probe_status;

static volatile uint32_t *const uart1 = (volatile uint32_t *)UINT32_C(0xe0002000);

static bool uart_write_byte(uint8_t byte)
{
    for (unsigned attempt = 0; attempt < UART_POLL_LIMIT; ++attempt) {
        if (!(uart1[UART_TX_STATUS / sizeof(*uart1)] & UART_FIFO_FULL)) {
            uart1[UART_TX_DATA / sizeof(*uart1)] = byte;
            return true;
        }
    }
    return false;
}

static bool uart_write_text(const char *text)
{
    for (; *text; ++text) {
        if (!uart_write_byte((uint8_t)*text)) {
            return false;
        }
    }
    return true;
}

void probe_main(void)
{
    if (startup_cookie != STARTUP_COOKIE || probe_status != 0) {
        probe_status = PROBE_BAD_MEMORY;
        return;
    }

    if (!uart_write_text("openNoxon native platform probe\r\n")) {
        probe_status = PROBE_UART_TIMEOUT;
        return;
    }
#ifdef PROBE_TEST_UI
    static const struct {
        bool (*check)(void);
        const char *marker;
    } tests[] = {
        {probe_ui_test, "openNoxon ARM UI IR Play/Stop LCD OK\r\n"},
        {probe_dhcp_test, "openNoxon ARM DHCP discover/offer/request/ack OK\r\n"},
        {probe_settings_test, "openNoxon ARM settings journal OK\r\n"},
        {probe_http_test, "openNoxon ARM HTTP MP3 headers and redirect OK\r\n"},
        {probe_pcm_test, "openNoxon ARM PCM attenuation and stop OK\r\n"},
        {nx_device_selftest, "openNoxon ARM radio event loop and maintenance OK\r\n"},
        {probe_macb_test, "openNoxon ARM MACB/MDIO and descriptors OK\r\n"},
    };
    for (unsigned i = 0; i < sizeof(tests) / sizeof(*tests); ++i) {
        if (!tests[i].check()) {
            probe_status = PROBE_TEST_ERROR + i;
            return;
        }
        if (!uart_write_text(tests[i].marker)) {
            probe_status = PROBE_UART_TIMEOUT;
            return;
        }
    }
#endif
    probe_status = PROBE_COMPLETE;
}
