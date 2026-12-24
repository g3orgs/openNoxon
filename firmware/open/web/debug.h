#ifndef OPENNOXON_WEB_DEBUG_H
#define OPENNOXON_WEB_DEBUG_H

#include <stdbool.h>
#include <stdint.h>

enum nx_web_debug_codec {
    NX_WEB_DEBUG_NONE, NX_WEB_DEBUG_MP3, NX_WEB_DEBUG_AAC, NX_WEB_DEBUG_OPUS,
    NX_WEB_DEBUG_TONE,
};

enum nx_web_debug_link {
    NX_WEB_DEBUG_OFFLINE, NX_WEB_DEBUG_LAN, NX_WEB_DEBUG_WLAN,
};

enum nx_web_debug_transport {
    NX_WEB_DEBUG_TRANSPORT_NONE, NX_WEB_DEBUG_HTTP, NX_WEB_DEBUG_HTTPS,
};

struct nx_web_debug {
    bool playing, buffering, cpu_sample, rate_sample;
    enum nx_web_debug_codec codec;
    enum nx_web_debug_link link;
    enum nx_web_debug_transport transport;
    uint32_t source_hz, output_hz, input_kbps, compressed_bytes, pcm_frames;
    uint32_t gaps, underruns, tcp_buffer_bytes, tcp_window_retries, tcp_pause_ms, decoder_us;
    uint32_t cpu_audio_pct, cpu_net_pct, cpu_wlan_pct;
};

#endif
