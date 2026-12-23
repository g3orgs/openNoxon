#ifndef OPENNOXON_RADIO_HTTP_H
#define OPENNOXON_RADIO_HTTP_H

#include <stddef.h>
#include <stdint.h>

#define RADIO_HTTP_HEADER_LIMIT 8192u
#define RADIO_HTTP_LINE_LIMIT 1152u
#define RADIO_HTTP_LOCATION_LIMIT 1024u

enum radio_http_result {
    RADIO_HTTP_MORE,
    RADIO_HTTP_AUDIO,
    RADIO_HTTP_REDIRECT,
    RADIO_HTTP_ERROR,
    RADIO_HTTP_PLAYLIST
};

enum radio_http_error {
    RADIO_HTTP_NO_ERROR,
    RADIO_HTTP_BAD_STATUS_LINE,
    RADIO_HTTP_BAD_STATUS,
    RADIO_HTTP_BAD_HEADER,
    RADIO_HTTP_HEADER_TOO_LARGE,
    RADIO_HTTP_DUPLICATE_HEADER,
    RADIO_HTTP_BAD_LOCATION,
    RADIO_HTTP_NOT_MP3,
    RADIO_HTTP_UNSUPPORTED_ENCODING,
    RADIO_HTTP_ICY_METADATA,
    RADIO_HTTP_TRUNCATED
};

struct radio_http {
    /* Public outcome. Location is populated for a redirect. */
    enum radio_http_result result;
    enum radio_http_error error;
    unsigned status;
    char location[RADIO_HTTP_LOCATION_LIMIT + 1];
    uint32_t content_length;
    unsigned has_content_length;

    /* Parser state. Allocate once per connection or reinitialize to reuse. */
    unsigned seen;
    unsigned bytes;
    unsigned line_length;
    unsigned fields;
    unsigned pending_cr;
    unsigned char line[RADIO_HTTP_LINE_LIMIT];
};

void radio_http_init(struct radio_http *response);
/* Call after init for .m3u paths served with a generic content type. */
void radio_http_expect_m3u(struct radio_http *response);
/* True for an accepted AAC payload in a build with AAC support. */
int radio_http_is_aac(const struct radio_http *response);
/* True for an accepted Ogg payload in a build with Opus support.
 * The Ogg decoder must verify the codec identification header. */
int radio_http_is_opus(const struct radio_http *response);

/*
 * Parse the next input fragment. On AUDIO, PLAYLIST or REDIRECT, *used ends at the
 * empty line after the last header. Bytes in [used, length) belong to the
 * body and are still in input. Further calls on a terminal result use zero
 * bytes. REDIRECT returns the Location for the caller to validate and
 * resolve under its own network policy.
 */
enum radio_http_result radio_http_feed(struct radio_http *response, const void *input,
                                       size_t length, size_t *used);

/* Notify the parser if the connection ends before it returns a result. */
enum radio_http_result radio_http_eof(struct radio_http *response);

#endif
