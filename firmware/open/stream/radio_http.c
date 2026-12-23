#include "radio_http.h"

enum header_flag {
    SEEN_TYPE = 1u << 0,
    SEEN_LOCATION = 1u << 1,
    SEEN_TRANSFER = 1u << 2,
    SEEN_ENCODING = 1u << 3,
    SEEN_METAINT = 1u << 4,
    SEEN_LENGTH = 1u << 5,
    TYPE_MP3 = 1u << 6,
    HAS_ICY_METADATA = 1u << 7,
    TYPE_M3U = 1u << 8,
    TYPE_GENERIC = 1u << 9,
    HINT_M3U = 1u << 10,
    TYPE_AAC = 1u << 11,
    TYPE_OGG = 1u << 12
};

void radio_http_init(struct radio_http *response)
{
    response->result = RADIO_HTTP_MORE;
    response->error = RADIO_HTTP_NO_ERROR;
    response->status = 0;
    response->location[0] = '\0';
    response->content_length = 0;
    response->has_content_length = 0;
    response->seen = 0;
    response->bytes = 0;
    response->line_length = 0;
    response->fields = 0;
    response->pending_cr = 0;
}

void radio_http_expect_m3u(struct radio_http *response)
{
    response->seen |= HINT_M3U;
}

int radio_http_is_aac(const struct radio_http *response)
{
    return response->result == RADIO_HTTP_AUDIO && (response->seen & TYPE_AAC);
}

int radio_http_is_opus(const struct radio_http *response)
{
    return response->result == RADIO_HTTP_AUDIO && (response->seen & TYPE_OGG);
}

static unsigned char lower_ascii(unsigned char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + ('a' - 'A')) : ch;
}

static int digit(unsigned char ch)
{
    return ch >= '0' && ch <= '9';
}

static int whitespace(unsigned char ch)
{
    return ch == ' ' || ch == '\t';
}

static int equal_word(const unsigned char *data, size_t size, const char *lower)
{
    size_t i = 0;
    while (i < size && lower[i] && lower_ascii(data[i]) == (unsigned char)lower[i])
        ++i;
    return i == size && lower[i] == '\0';
}

static int token(unsigned char ch)
{
    unsigned char lower = lower_ascii(ch);
    if ((lower >= 'a' && lower <= 'z') || digit(ch))
        return 1;
    switch (ch) {
    case '!': case '#': case '$': case '%': case '&': case '\'': case '*':
    case '+': case '-': case '.': case '^': case '_': case '`': case '|': case '~':
        return 1;
    default:
        return 0;
    }
}

static int redirect(unsigned status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

static enum radio_http_error status_line(struct radio_http *response)
{
    const unsigned char *line = response->line;
    unsigned size = response->line_length;
    unsigned index;
    if (size >= 12 && (equal_word(line, 9, "http/1.0 ") ||
                       equal_word(line, 9, "http/1.1 "))) {
        index = 9;
    } else if (size >= 7 && equal_word(line, 4, "icy ")) {
        index = 4;
    } else {
        return RADIO_HTTP_BAD_STATUS_LINE;
    }
    if (!digit(line[index]) || !digit(line[index + 1]) || !digit(line[index + 2]) ||
        (size > index + 3 && line[index + 3] != ' '))
        return RADIO_HTTP_BAD_STATUS_LINE;

    response->status = (unsigned)(line[index] - '0') * 100u
        + (unsigned)(line[index + 1] - '0') * 10u + (unsigned)(line[index + 2] - '0');
    if (response->status == 200 || (index == 9 && redirect(response->status)))
        return RADIO_HTTP_NO_ERROR;
    return RADIO_HTTP_BAD_STATUS;
}

static unsigned field_flag(const unsigned char *name, size_t size)
{
    if (equal_word(name, size, "content-type"))
        return SEEN_TYPE;
    if (equal_word(name, size, "location"))
        return SEEN_LOCATION;
    if (equal_word(name, size, "transfer-encoding"))
        return SEEN_TRANSFER;
    if (equal_word(name, size, "content-encoding"))
        return SEEN_ENCODING;
    if (equal_word(name, size, "icy-metaint"))
        return SEEN_METAINT;
    if (equal_word(name, size, "content-length"))
        return SEEN_LENGTH;
    return 0;
}

static enum radio_http_error store_location(struct radio_http *response,
                                            const unsigned char *value, size_t size)
{
    if (!size || size > RADIO_HTTP_LOCATION_LIMIT)
        return RADIO_HTTP_BAD_LOCATION;
    for (size_t i = 0; i < size; ++i) {
        if (value[i] <= ' ' || value[i] > '~')
            return RADIO_HTTP_BAD_LOCATION;
    }
    for (size_t i = 0; i < size; ++i)
        response->location[i] = (char)value[i];
    response->location[size] = '\0';
    return RADIO_HTTP_NO_ERROR;
}

static enum radio_http_error content_length(struct radio_http *response,
                                            const unsigned char *value, size_t size)
{
    uint32_t length = 0;
    for (size_t i = 0; i < size; ++i) {
        if (!digit(value[i]))
            return RADIO_HTTP_BAD_HEADER;
        uint32_t next = (uint32_t)(value[i] - '0');
        if (length > (UINT32_MAX - next) / 10u)
            return RADIO_HTTP_BAD_HEADER;
        length = length * 10u + next;
    }
    if (!size)
        return RADIO_HTTP_BAD_HEADER;
    response->content_length = length;
    response->has_content_length = 1;
    return RADIO_HTTP_NO_ERROR;
}

static enum radio_http_error header(struct radio_http *response)
{
    const unsigned char *line = response->line;
    unsigned length = response->line_length;
    unsigned colon = 0;
    while (colon < length && token(line[colon]))
        ++colon;
    if (!colon || colon == length || line[colon] != ':')
        return RADIO_HTTP_BAD_HEADER;

    unsigned flag = field_flag(line, colon);
    if (!flag)
        return RADIO_HTTP_NO_ERROR;
    if (response->seen & flag)
        return RADIO_HTTP_DUPLICATE_HEADER;
    response->seen |= flag;

    unsigned start = colon + 1;
    while (start < length && whitespace(line[start]))
        ++start;
    while (length > start && whitespace(line[length - 1]))
        --length;
    const unsigned char *value = line + start;
    size_t size = length - start;

    if (flag == SEEN_TYPE) {
        size_t end = 0;
        while (end < size && value[end] != ';')
            ++end;
        while (end && whitespace(value[end - 1]))
            --end;
        if (equal_word(value, end, "audio/mpeg"))
            response->seen |= TYPE_MP3;
#ifdef NOXON_AAC
        else if (equal_word(value, end, "audio/aac") || equal_word(value, end, "audio/aacp"))
            response->seen |= TYPE_AAC;
#endif
#ifdef NOXON_OPUS
        else if (equal_word(value, end, "application/ogg") || equal_word(value, end, "audio/ogg"))
            response->seen |= TYPE_OGG;
#endif
        else if (equal_word(value, end, "audio/x-mpegurl") ||
                 equal_word(value, end, "audio/mpegurl") ||
                 equal_word(value, end, "application/x-mpegurl") ||
                 equal_word(value, end, "application/mpegurl") ||
                 equal_word(value, end, "application/vnd.apple.mpegurl"))
            response->seen |= TYPE_M3U;
        else if (equal_word(value, end, "text/plain") ||
                 equal_word(value, end, "application/octet-stream"))
            response->seen |= TYPE_GENERIC;
    } else if (flag == SEEN_TRANSFER || flag == SEEN_ENCODING) {
        if (!equal_word(value, size, "identity"))
            return RADIO_HTTP_UNSUPPORTED_ENCODING;
    } else if (flag == SEEN_METAINT) {
        if (!size)
            return RADIO_HTTP_BAD_HEADER;
        for (size_t i = 0; i < size; ++i) {
            if (!digit(value[i]))
                return RADIO_HTTP_BAD_HEADER;
            if (value[i] != '0')
                response->seen |= HAS_ICY_METADATA;
        }
    } else if (flag == SEEN_LENGTH) {
        return content_length(response, value, size);
    } else if (flag == SEEN_LOCATION) {
        return store_location(response, value, size);
    }
    return RADIO_HTTP_NO_ERROR;
}

static enum radio_http_error finish_line(struct radio_http *response)
{
    if (!response->status)
        return status_line(response);
    if (response->line_length)
        return ++response->fields <= 64u ? header(response) : RADIO_HTTP_HEADER_TOO_LARGE;
    if (redirect(response->status)) {
        if (!response->location[0])
            return RADIO_HTTP_BAD_LOCATION;
        response->result = RADIO_HTTP_REDIRECT;
    } else {
        int playlist = (response->seen & TYPE_M3U) ||
            ((response->seen & HINT_M3U) &&
             (!(response->seen & SEEN_TYPE) || (response->seen & TYPE_GENERIC)));
        if (!(response->seen & (TYPE_MP3 | TYPE_AAC | TYPE_OGG)) && !playlist)
            return RADIO_HTTP_NOT_MP3;
        if (response->seen & HAS_ICY_METADATA)
            return RADIO_HTTP_ICY_METADATA;
        response->location[0] = '\0';
        response->result = playlist ? RADIO_HTTP_PLAYLIST : RADIO_HTTP_AUDIO;
    }
    return RADIO_HTTP_NO_ERROR;
}

static enum radio_http_result fail(struct radio_http *response, enum radio_http_error error)
{
    response->error = error;
    response->result = RADIO_HTTP_ERROR;
    return response->result;
}

enum radio_http_result radio_http_feed(struct radio_http *response, const void *input,
                                       size_t length, size_t *used)
{
    const unsigned char *data = input;
    *used = 0;
    while (*used < length && response->result == RADIO_HTTP_MORE) {
        unsigned char ch = data[(*used)++];
        if (++response->bytes > RADIO_HTTP_HEADER_LIMIT)
            return fail(response, RADIO_HTTP_HEADER_TOO_LARGE);
        if (response->pending_cr && ch != '\n')
            return fail(response, RADIO_HTTP_BAD_HEADER);
        if (ch == '\r') {
            response->pending_cr = 1;
        } else if (ch == '\n') {
            enum radio_http_error error = finish_line(response);
            if (error != RADIO_HTTP_NO_ERROR)
                return fail(response, error);
            response->line_length = 0;
            response->pending_cr = 0;
        } else {
            if ((ch < 32u && ch != '\t') || ch == 127u)
                return fail(response, RADIO_HTTP_BAD_HEADER);
            if (response->line_length == RADIO_HTTP_LINE_LIMIT)
                return fail(response, RADIO_HTTP_HEADER_TOO_LARGE);
            response->line[response->line_length++] = ch;
        }
    }
    return response->result;
}

enum radio_http_result radio_http_eof(struct radio_http *response)
{
    return response->result == RADIO_HTTP_MORE ? fail(response, RADIO_HTTP_TRUNCATED)
                                              : response->result;
}
