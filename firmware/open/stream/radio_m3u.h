#ifndef OPENNOXON_RADIO_M3U_H
#define OPENNOXON_RADIO_M3U_H

#include <stddef.h>

enum radio_m3u_result {
    RADIO_M3U_NO_URL,
    RADIO_M3U_URL,
    RADIO_M3U_AAC_ONLY,
    RADIO_M3U_HLS,
    RADIO_M3U_OPUS_ONLY
};

/* Parse a complete bounded playlist with no required terminator. The body
 * and destination must be separate buffers. Choose the first fitting URL,
 * AAC_ONLY or OPUS_ONLY entry, in that order. Other results leave it empty. */
enum radio_m3u_result radio_m3u_parse(const void *body, size_t size,
                                     char *url, size_t capacity);

#endif
