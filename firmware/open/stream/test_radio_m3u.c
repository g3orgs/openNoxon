#include "radio_m3u.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void check(const void *body, size_t size, enum radio_m3u_result expected, const char *entry)
{
    char url[128] = "stale";
    assert(radio_m3u_parse(body, size, url, sizeof url) == expected);
    assert(!strcmp(url, entry));
}

#define CHECK(text, result, entry) check(text, sizeof(text) - 1, result, entry)

int main(void)
{
    CHECK("\xef\xbb\xbf#EXTM3U\r\n\r\n #EXTINF:-1,Radio\r\n"
          " https://a.example/stream/aacp?codec=AACp \r\n", RADIO_M3U_AAC_ONLY,
          "https://a.example/stream/aacp?codec=AACp");
    CHECK("#EXTM3U\nhttps://a.example/live.AACP\nhttps://a.example/only.AAC?one=1\n",
          RADIO_M3U_AAC_ONLY, "https://a.example/live.AACP");
    CHECK("#EXTM3U\nhttps://a.example/stream/aac/\n//example.test/live.OPUS\n"
          "  HtTpS://b.example:443/live.mp3?keep=AAC&X=Y  \r\n /other",
          RADIO_M3U_URL, "HtTpS://b.example:443/live.mp3?keep=AAC&X=Y");
    CHECK("//a.example/radio?file=.aac\n/root-relative", RADIO_M3U_URL,
          "//a.example/radio?file=.aac");
    CHECK("/radio.mp3?format=test#anchor\r", RADIO_M3U_URL,
          "/radio.mp3?format=test#anchor");
    CHECK("../radio/stream.mp3", RADIO_M3U_URL, "../radio/stream.mp3");
    CHECK("stream.mp3", RADIO_M3U_URL, "stream.mp3");
    CHECK("aacp?keep=token", RADIO_M3U_AAC_ONLY, "aacp?keep=token");
    CHECK("https://a.aac", RADIO_M3U_URL, "https://a.aac");
    CHECK("#EXTM3U\nhttps://a.example/stream.opus\n/next/live.aac\n",
          RADIO_M3U_AAC_ONLY, "/next/live.aac");
#ifdef NOXON_OPUS
    CHECK("#EXTM3U\n../dlf/stream.OPUS?aggregator=web&sid=fixture\n/fallback.opus\n",
          RADIO_M3U_OPUS_ONLY, "../dlf/stream.OPUS?aggregator=web&sid=fixture");
    CHECK("https://a.example/live.ogg", RADIO_M3U_OPUS_ONLY, "https://a.example/live.ogg");
    CHECK("stream.oga", RADIO_M3U_OPUS_ONLY, "stream.oga");
#else
    CHECK("#EXTM3U\n../dlf/stream.OPUS?aggregator=web&sid=fixture\n/fallback.opus\n",
          RADIO_M3U_NO_URL, "");
    CHECK("https://a.example/live.ogg", RADIO_M3U_NO_URL, "");
    CHECK("stream.oga", RADIO_M3U_NO_URL, "");
#endif

    CHECK("#EXTM3U\nhttps://a.example/looks-like.mp3\n #EXT-X-TARGETDURATION:10\n",
          RADIO_M3U_HLS, "");
    CHECK("#EXTM3U\nhttps://a.example/live.aac\n#Ext-X-Media-Sequence:1",
          RADIO_M3U_HLS, "");
    CHECK("#EXTM3U\r\n\r\n  \r\n#EXTINF:-1,Empty\n", RADIO_M3U_NO_URL, "");
    CHECK("ftp://a.example/radio.mp3\nfile:/a.mp3\nhttp://u@a.example/radio\n"
          "https://a.example:65536/radio\n//a.example:0/radio\nhttps:///empty\n"
          "http://a.example/radio.flac\nhttp://a.example/list.m3u8\n?next=1",
          RADIO_M3U_NO_URL, "");
    CHECK("http://a.example/binary\0.mp3\n/line\rbreak\n/in\tside\n"
          "/del\x7f/p\n/bad\\path\n/a\xc2\xa0" "b\n", RADIO_M3U_NO_URL, "");

    const unsigned char bounded[] = {'/', 'm', 'p', '3', 'U', 'N', 'R', 'E', 'A', 'D'};
    check(bounded, 4, RADIO_M3U_URL, "/mp3");
    check(NULL, 0, RADIO_M3U_NO_URL, "");
    char small[5];
    static const char different_lengths[] = "/first-long\n/mp3\n";
    assert(radio_m3u_parse(different_lengths, sizeof different_lengths - 1,
                           small, sizeof small) == RADIO_M3U_URL);
    assert(!strcmp(small, "/mp3"));
    assert(radio_m3u_parse(different_lengths, sizeof different_lengths - 1,
                           small, sizeof small - 1) == RADIO_M3U_NO_URL);
    assert(small[0] == '\0');
    puts("M3U: bounded HTTP(S) and relative links, AAC selection, HLS rejection and controls OK");
    return 0;
}
