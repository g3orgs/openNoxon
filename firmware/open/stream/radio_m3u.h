#ifndef OPENNOXON_RADIO_M3U_H
#define OPENNOXON_RADIO_M3U_H

#include <stddef.h>

enum radio_m3u_result {
    RADIO_M3U_NO_URL,
    RADIO_M3U_URL,
    RADIO_M3U_AAC_ONLY,
    RADIO_M3U_HLS
};

/* Parse a complete bounded playlist with no required terminator. The body
 * and destination must be separate buffers. URL and AAC_ONLY supply the
 * first fitting entry of their type; other results leave the output empty. */
enum radio_m3u_result radio_m3u_parse(const void *body, size_t size,
                                     char *url, size_t capacity);

#endif
