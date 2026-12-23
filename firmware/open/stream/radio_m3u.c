#include "radio_m3u.h"

static unsigned char lower_ascii(unsigned char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (unsigned char)(ch + 'a' - 'A') : ch;
}

static int starts_with(const unsigned char *text, size_t length, const char *prefix)
{
    for (; *prefix; ++prefix) {
        if (!length || lower_ascii(*text++) != (unsigned char)*prefix) return 0;
        --length;
    }
    return 1;
}

static int ends_with(const unsigned char *text, size_t length, const char *suffix)
{
    size_t suffix_length = 0;
    while (suffix[suffix_length]) ++suffix_length;
    return length >= suffix_length &&
           starts_with(text + length - suffix_length, suffix_length, suffix);
}

static int host_character(unsigned char ch)
{
    ch = lower_ascii(ch);
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-';
}

static int path_start(const unsigned char *line, size_t size, size_t *path)
{
    size_t pos = 0;
    if (starts_with(line, size, "https://")) pos = 8;
    else if (starts_with(line, size, "http://")) pos = 7;
    else if (starts_with(line, size, "//")) pos = 2;
    if (pos) {
        size_t host = pos;
        while (pos < size && host_character(line[pos])) ++pos;
        if (pos == host) return 0;
        if (pos < size && line[pos] == ':') {
            unsigned port = 0;
            ++pos;
            while (pos < size && line[pos] >= '0' && line[pos] <= '9') {
                port = port * 10u + (unsigned)(line[pos++] - '0');
                if (port > 65535u) return 0;
            }
            if (!port) return 0;
        }
        if (pos < size && line[pos] != '/' && line[pos] != '?' && line[pos] != '#') return 0;
    } else {
        if (line[0] == '?') return 0;
        /* A relative URL cannot have a colon in its first segment. */
        for (size_t i = 0; i < size && line[i] != '/' && line[i] != '?' && line[i] != '#'; ++i)
            if (line[i] == ':') return 0;
    }
    *path = pos;
    return 1;
}

static enum radio_m3u_result media_type(const unsigned char *line, size_t length)
{
    for (size_t i = 0; i < length; ++i) {
        unsigned char ch = line[i];
        if (ch <= 0x20 || ch >= 0x7f || ch == '\\' || ch == '<' || ch == '>' ||
            ch == '"' || ch == '{' || ch == '}' || ch == '|' || ch == '^' || ch == '`')
            return RADIO_M3U_NO_URL;
    }

    size_t start;
    if (!path_start(line, length, &start)) return RADIO_M3U_NO_URL;
    size_t end = start;
    while (end < length && line[end] != '?' && line[end] != '#') ++end;
    while (end > start && line[end - 1] == '/') --end;
    const unsigned char *path = line + start;
    size_t path_length = end - start;
    if (ends_with(path, path_length, ".aac") || ends_with(path, path_length, ".aacp") ||
        ends_with(path, path_length, "/aac") || ends_with(path, path_length, "/aacp") ||
        (path_length == 3 && starts_with(path, path_length, "aac")) ||
        (path_length == 4 && starts_with(path, path_length, "aacp")))
        return RADIO_M3U_AAC_ONLY;

#ifdef NOXON_OPUS
    if (ends_with(path, path_length, ".opus") || ends_with(path, path_length, ".ogg") ||
        ends_with(path, path_length, ".oga"))
        return RADIO_M3U_OPUS_ONLY;
#endif

    static const char *const unsupported_extensions[] = {
        ".m3u8", ".pls", ".ogg", ".oga", ".opus", ".flac", ".wav", ".m4a", ".mp4", ".wma"
    };
    for (size_t i = 0; i < sizeof unsupported_extensions / sizeof *unsupported_extensions; ++i)
        if (ends_with(path, path_length, unsupported_extensions[i])) return RADIO_M3U_NO_URL;
    return RADIO_M3U_URL;
}

enum radio_m3u_result radio_m3u_parse(const void *body, size_t size, char *url, size_t capacity)
{
    if (!url || !capacity) return RADIO_M3U_NO_URL;
    url[0] = '\0';
    if (!body) return RADIO_M3U_NO_URL;

    const unsigned char *text = body;
    size_t pos = 0;
    if (size >= 3 && text[0] == 0xef && text[1] == 0xbb && text[2] == 0xbf) pos = 3;
    const unsigned char *chosen = NULL;
    size_t chosen_size = 0;
    enum radio_m3u_result selected = RADIO_M3U_NO_URL;
    while (pos < size) {
        size_t start = pos;
        while (pos < size && text[pos] != '\n') ++pos;
        size_t end = pos;
        if (pos < size) ++pos;
        while (start < end && text[start] == ' ') ++start;
        while (end > start && (text[end - 1] == '\r' || text[end - 1] == ' ')) --end;
        size_t length = end - start;
        if (!length) continue;

        const unsigned char *line = text + start;
        if (line[0] == '#') {
            if (starts_with(line, length, "#ext-x-")) return RADIO_M3U_HLS;
            continue;
        }
        if (selected == RADIO_M3U_URL || length >= capacity) continue;
        enum radio_m3u_result type = media_type(line, length);
        /* Prefer URL over AAC_ONLY over OPUS_ONLY, keeping the first of each. */
        if (type != RADIO_M3U_NO_URL && (!chosen || type < selected)) {
            chosen = line;
            chosen_size = length;
            selected = type;
        }
    }

    for (size_t i = 0; i < chosen_size; ++i) url[i] = (char)chosen[i];
    url[chosen_size] = '\0';
    return selected;
}
