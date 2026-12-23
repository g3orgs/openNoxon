#include "radio_http.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

enum test_codec { MP3, AAC, OPUS };

static void check_audio(const unsigned char *message, size_t length, size_t header_size,
                        enum test_codec codec)
{
    for (size_t split = 0; split <= length; ++split) {
        struct radio_http response;
        size_t used;
        radio_http_init(&response);
        assert(!radio_http_is_aac(&response));
        assert(!radio_http_is_opus(&response));
        enum radio_http_result result = radio_http_feed(&response, message, split, &used);
        if (split < header_size) {
            assert(result == RADIO_HTTP_MORE && used == split);
            result = radio_http_feed(&response, message + split, length - split, &used);
            assert(used == header_size - split);
        } else {
            assert(used == header_size);
        }
        assert(result == RADIO_HTTP_AUDIO);
        assert(radio_http_is_aac(&response) == (codec == AAC));
        assert(radio_http_is_opus(&response) == (codec == OPUS));
        assert(response.status == 200 && response.location[0] == '\0');
        assert(radio_http_feed(&response, message, length, &used) == RADIO_HTTP_AUDIO);
        assert(used == 0);
    }

    struct radio_http response;
    radio_http_init(&response);
    for (size_t i = 0; i < header_size; ++i) {
        size_t used;
        enum radio_http_result result = radio_http_feed(&response, message + i, 1, &used);
        assert(result == (i + 1 == header_size ? RADIO_HTTP_AUDIO : RADIO_HTTP_MORE));
        assert(used == 1);
    }
}

static void mp3_and_icy(void)
{
    static const unsigned char message[] =
        "HTTP/1.1 200 OK\r\n"
        "Content-Type:\t Audio/MPEG ; x=1\r\n"
        "Icy-MetaInt: 0\r\n"
        "X-Station: Demo FM\r\n"
        "Content-Length: 6\r\n"
        "\r\n"
        "\xff\xfb\x00\x90\x12\x7f";
    check_audio(message, sizeof(message) - 1, sizeof(message) - 7, MP3);
    struct radio_http response;
    size_t used;
    radio_http_init(&response);
    assert(radio_http_feed(&response, message, sizeof(message) - 1, &used) == RADIO_HTTP_AUDIO);
    assert(used == sizeof(message) - 7);
    assert(response.has_content_length && response.content_length == 6);
    assert(radio_http_eof(&response) == RADIO_HTTP_AUDIO);

    static const unsigned char icy[] =
        "ICY 200 OK\r\nContent-Type: audio/mpeg\r\n\r\n\xff\xfb";
    check_audio(icy, sizeof(icy) - 1, sizeof(icy) - 3, MP3);

    static const unsigned char legacy[] =
        "HTTP/1.0 200\nContent-Type: audio/mpeg\nTransfer-Encoding: Identity\n\n\xff\xfb";
    check_audio(legacy, sizeof(legacy) - 1, sizeof(legacy) - 3, MP3);
}

#ifdef NOXON_AAC
static void aac_audio(void)
{
    static const unsigned char aac[] =
        "HTTP/1.1 200 OK\r\nContent-Type: audio/aac\r\n\r\n\xff\xf1";
    check_audio(aac, sizeof aac - 1, sizeof aac - 3, AAC);

    static const unsigned char aacp[] =
        "ICY 200 OK\r\nContent-Type: Audio/AACP; codec=adts\r\n"
        "Icy-MetaInt: 0\r\n\r\n\xff\xf1";
    check_audio(aacp, sizeof aacp - 1, sizeof aacp - 3, AAC);
}
#endif

#ifdef NOXON_OPUS
static void opus_audio(void)
{
    static const unsigned char ogg[] =
        "HTTP/1.1 200 OK\r\nContent-Type: application/ogg\r\n\r\nOggS";
    check_audio(ogg, sizeof ogg - 1, sizeof ogg - 5, OPUS);

    static const unsigned char with_parameter[] =
        "HTTP/1.0 200 OK\r\nContent-Type: Audio/Ogg; codecs=opus\r\n\r\nOggS";
    check_audio(with_parameter, sizeof with_parameter - 1, sizeof with_parameter - 5, OPUS);
}
#endif

static void redirects(void)
{
    const unsigned codes[] = {301, 302, 303, 307, 308};
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        char buffer[256];
        const char *target = i % 2 ? "/live/song?format=mp3" : "http://example.test/stream?br=192";
        int header_size = snprintf(buffer, sizeof(buffer),
                                   "HTTP/1.0 %u Redirect\r\n"
                                   "Location: %s\r\nContent-Type: text/html\r\n\r\n",
                                   codes[i], target);
        assert(header_size > 0 && (size_t)header_size + 2 < sizeof(buffer));
        memcpy(buffer + header_size, "OK", 2);
        for (size_t split = 0; split < (size_t)header_size; ++split) {
            struct radio_http response;
            size_t used;
            radio_http_init(&response);
            assert(radio_http_feed(&response, buffer, split, &used) == RADIO_HTTP_MORE);
            assert(used == split);
            assert(radio_http_feed(&response, buffer + split, (size_t)header_size + 2 - split,
                                   &used) == RADIO_HTTP_REDIRECT);
            assert(split + used == (size_t)header_size);
            assert(!strcmp(response.location, target) && response.status == codes[i]);
        }
    }
}

static void invalid_responses(void)
{
    static const struct {
        enum radio_http_error expected;
        const char *message;
    } cases[] = {
        {RADIO_HTTP_BAD_STATUS_LINE, "HTTP/1.1 two\r\n"},
        {RADIO_HTTP_BAD_STATUS, "HTTP/1.0 404 Missing\r\n\r\n"},
        {RADIO_HTTP_NOT_MP3, "HTTP/1.0 200 OK\r\n\r\n"},
        {RADIO_HTTP_NOT_MP3, "HTTP/1.0 200 OK\r\nContent-Type: text/html\r\n\r\n"},
        {RADIO_HTTP_BAD_HEADER, "HTTP/1.1 200 OK\r\nBad name: data\r\n\r\n"},
        {RADIO_HTTP_BAD_HEADER, "HTTP/1.1 200 OK\r\n Folded: data\r\n\r\n"},
        {RADIO_HTTP_BAD_HEADER, "HTTP/1.1 200 OK\rX-Other: data\r\n\r\n"},
        {RADIO_HTTP_BAD_HEADER, "HTTP/1.0 200 OK\r\nContent-Length: 4294967296\r\n\r\n"},
        {RADIO_HTTP_BAD_HEADER, "ICY 200 OK\r\nIcy-MetaInt: omitted\r\n\r\n"},
        {RADIO_HTTP_UNSUPPORTED_ENCODING, "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"},
        {RADIO_HTTP_UNSUPPORTED_ENCODING, "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n"},
        {RADIO_HTTP_ICY_METADATA, "ICY 200 OK\r\nContent-Type: audio/mpeg\r\nIcy-MetaInt: 8192\r\n\r\n"},
#ifdef NOXON_AAC
        {RADIO_HTTP_ICY_METADATA, "ICY 200 OK\r\nContent-Type: audio/aacp\r\nIcy-MetaInt: 8192\r\n\r\n"},
#else
        {RADIO_HTTP_NOT_MP3, "HTTP/1.1 200 OK\r\nContent-Type: audio/aac\r\n\r\n"},
#endif
#ifdef NOXON_OPUS
        {RADIO_HTTP_ICY_METADATA, "ICY 200 OK\r\nContent-Type: audio/ogg\r\nIcy-MetaInt: 8192\r\n\r\n"},
#else
        {RADIO_HTTP_NOT_MP3, "HTTP/1.1 200 OK\r\nContent-Type: application/ogg\r\n\r\n"},
        {RADIO_HTTP_NOT_MP3, "HTTP/1.1 200 OK\r\nContent-Type: audio/ogg\r\n\r\n"},
#endif
        {RADIO_HTTP_BAD_LOCATION, "HTTP/1.0 302 Found\r\n\r\n"},
        {RADIO_HTTP_BAD_LOCATION, "HTTP/1.0 302 Found\r\nLocation: /two words\r\n\r\n"},
        {RADIO_HTTP_DUPLICATE_HEADER, "HTTP/1.0 302 Found\r\nLocation: /a\r\nLocation: /b\r\n\r\n"},
        {RADIO_HTTP_DUPLICATE_HEADER,
         "HTTP/1.0 200 OK\r\nContent-Length: 32\r\nContent-Length: 33\r\n\r\n"},
    };
    struct radio_http response;
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        size_t used;
        radio_http_init(&response);
        assert(radio_http_feed(&response, cases[i].message, strlen(cases[i].message), &used)
               == RADIO_HTTP_ERROR);
        assert(response.error == cases[i].expected);
        assert(!radio_http_is_aac(&response));
        assert(!radio_http_is_opus(&response));
    }
    size_t used;
    static const char incomplete[] = "HTTP/1.1 200 OK\r\nContent-Type:";
    radio_http_init(&response);
    assert(radio_http_feed(&response, incomplete, sizeof(incomplete) - 1, &used) == RADIO_HTTP_MORE);
    assert(radio_http_eof(&response) == RADIO_HTTP_ERROR && response.error == RADIO_HTTP_TRUNCATED);
}

static void caps(void)
{
    struct radio_http response;
    size_t used;
    unsigned char buffer[RADIO_HTTP_HEADER_LIMIT + RADIO_HTTP_LINE_LIMIT];

    static const char long_header[] = "HTTP/1.0 200 OK\r\nX-Long: ";
    memcpy(buffer, long_header, sizeof(long_header) - 1);
    memset(buffer + sizeof(long_header) - 1, 'a', RADIO_HTTP_LINE_LIMIT);
    radio_http_init(&response);
    assert(radio_http_feed(&response, buffer, sizeof(long_header) - 1 + RADIO_HTTP_LINE_LIMIT, &used)
           == RADIO_HTTP_ERROR && response.error == RADIO_HTTP_HEADER_TOO_LARGE);

    static const char status[] = "HTTP/1.0 302 Found\r\n";
    static const char location[] = "Location: /";
    memcpy(buffer, status, sizeof(status) - 1);
    memcpy(buffer + sizeof(status) - 1, location, sizeof(location) - 1);
    size_t size = sizeof(status) - 1 + sizeof(location) - 1;
    memset(buffer + size, 'a', RADIO_HTTP_LOCATION_LIMIT);
    size += RADIO_HTTP_LOCATION_LIMIT - 1;
    const char end[] = "\r\n\r\n";
    memcpy(buffer + size, end, sizeof(end) - 1);
    radio_http_init(&response);
    assert(radio_http_feed(&response, buffer, size + 4, &used) == RADIO_HTTP_REDIRECT);
    assert(strlen(response.location) == RADIO_HTTP_LOCATION_LIMIT);
    buffer[size++] = 'a';
    memcpy(buffer + size, end, sizeof(end) - 1);
    radio_http_init(&response);
    assert(radio_http_feed(&response, buffer, size + 4, &used) == RADIO_HTTP_ERROR);
    assert(response.error == RADIO_HTTP_BAD_LOCATION);

    memcpy(buffer, status, sizeof(status) - 1);
    size = sizeof(status) - 1;
    while (size < RADIO_HTTP_HEADER_LIMIT) {
        memcpy(buffer + size, "X: ", 3);
        memset(buffer + size + 3, 'a', 256);
        memcpy(buffer + size + 259, "\r\n", 2);
        size += 261;
    }
    radio_http_init(&response);
    assert(radio_http_feed(&response, buffer, size, &used) == RADIO_HTTP_ERROR);
    assert(response.error == RADIO_HTTP_HEADER_TOO_LARGE && used == RADIO_HTTP_HEADER_LIMIT + 1);
}

static void playlists(void)
{
    struct radio_http response;
    size_t used;
    static const char explicit_m3u[] =
        "HTTP/1.0 200 OK\r\nContent-Type: Audio/X-MpegURL; charset=UTF-8\r\n"
        "Content-Length: 8\r\n\r\n#EXTM3U\n";
    radio_http_init(&response);
    assert(radio_http_feed(&response, explicit_m3u, sizeof explicit_m3u - 1, &used)
           == RADIO_HTTP_PLAYLIST);
    assert(response.has_content_length && response.content_length == 8);
    assert(sizeof explicit_m3u - 1 - used == 8);

    static const char generic_m3u[] = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n\r\n";
    radio_http_init(&response);
    assert(radio_http_feed(&response, generic_m3u, sizeof generic_m3u - 1, &used)
           == RADIO_HTTP_ERROR);
    radio_http_init(&response);
    radio_http_expect_m3u(&response);
    assert(radio_http_feed(&response, generic_m3u, sizeof generic_m3u - 1, &used)
           == RADIO_HTTP_PLAYLIST);

    static const char html[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n";
    radio_http_init(&response);
    radio_http_expect_m3u(&response);
    assert(radio_http_feed(&response, html, sizeof html - 1, &used) == RADIO_HTTP_ERROR);
}

int main(void)
{
    mp3_and_icy();
#ifdef NOXON_AAC
    aac_audio();
#endif
#ifdef NOXON_OPUS
    opus_audio();
#endif
    redirects();
    playlists();
    invalid_responses();
    caps();
    puts("HTTP 1.0/1.1, ICY, alle Redirect-Codes, Fragmentgrenzen und Fehler geprüft.");
    return 0;
}
