#ifndef OPENNOXON_STANDALONE_BOARD_H
#define OPENNOXON_STANDALONE_BOARD_H

#include "../audio/standalone_audio.h"
#include "../platform/st7565s.h"

struct nx_board {
    uint8_t mac[6];
    bool ethernet;
    const struct nx_lcd_bus *lcd;
    const struct nx_audio_sink *audio;
};

const struct nx_board *nx_board_init(void);
uint32_t nx_board_millis(void *context);
uint32_t nx_board_random(void *context);
bool nx_board_link(void);
int nx_board_transmit(void *context, const uint8_t *frame, size_t size);
int nx_board_receive(uint8_t *frame, size_t capacity);
int nx_board_read_char(void);
void nx_board_log(const char *text);
void nx_board_service(void);
#ifdef NX_BOARD_LCD_FINE
bool nx_board_lcd_fine_enable(void);
bool nx_board_lcd_fine_watch(void);
void nx_board_lcd_fine_pause(void);
void nx_board_lcd_fine_resume(void);
void nx_board_lcd_fine_report(void);
void nx_board_lcd_fine_off(void);
#endif
#ifdef NX_BOARD_WLAN_DIAG
void nx_board_wlan_probe(void);
#endif
#ifdef NX_BOARD_WLAN_FW_DIAG
void nx_board_wlan_start_test(void);
void nx_board_wlan_scan(unsigned request);
#endif
#if defined(NX_BOARD_ETHERNET)
bool nx_board_update_key(int byte, bool stopped);
bool nx_board_restart_key(int byte, bool ready);
#endif
#if defined(NX_BOARD_KEYS) || defined(NX_BOARD_AUDIO) || defined(NX_BOARD_LCD_SELECT)
void nx_board_flush_log(void);
uint32_t nx_board_log_dropped(void);
bool nx_board_log_idle(void);
#endif
#ifdef NX_BOARD_AUDIO
bool nx_board_cache_start(void);
bool nx_board_cache_profile(unsigned mode);
unsigned nx_board_cache_mode(void);
const struct nx_audio_sink *nx_board_audio_init(void);
void nx_board_audio_poll(void);
int nx_board_audio_state(void);
unsigned nx_board_audio_queued(void);
unsigned nx_board_audio_gaps(void);
uint32_t nx_board_audio_underruns(void);
void nx_board_audio_mute(bool muted);
void nx_board_audio_buffered(bool buffered);
void nx_board_audio_long_lead(bool enabled);
void nx_board_audio_report(void);
void nx_board_audio_precision(bool fine);
void nx_board_pcm_snapshot(void);
void nx_board_dma_report(void);
void nx_board_dma_metrics_report(void);
void nx_board_uint(const char *label, uint32_t value);
#endif

#endif
