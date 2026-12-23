/* Included by noxon_ui.c. The board and simulator supply a wrapping ms
 * counter. A network sample is UTC, a manually set time is already local. */
const struct nx_clock_config *nx_clock_config(void) { return &radio.clock; }
const char *nx_clock_time(void) { return radio.hhmm; }
int nx_clock_synced(void) { return radio.clock.ntp && radio.clock_valid; }

int nx_clock_utc(uint32_t *unix_time)
{
    if (!unix_time || !nx_clock_synced()) return 0;
    *unix_time = radio.clock_seconds;
    return 1;
}

static int clock_config_valid(const struct nx_clock_config *cfg)
{
    return (unsigned)cfg->ntp <= 1 && (unsigned)cfg->dst <= 1 &&
           cfg->offset >= -720 && cfg->offset <= 840 && !(cfg->offset % 15) &&
           host_valid(cfg->server, sizeof cfg->server);
}

static int clock_pair(const char *p)
{
    if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return -1;
    return (p[0] - '0') * 10 + p[1] - '0';
}

static void format_time(char out[6], unsigned hour, unsigned minute)
{
    out[0] = (char)('0' + hour / 10);
    out[1] = (char)('0' + hour % 10);
    out[2] = ':';
    out[3] = (char)('0' + minute / 10);
    out[4] = (char)('0' + minute % 10);
    out[5] = 0;
}

/* EU summer time runs from 01:00 UTC on the last Sunday in March
 * to 01:00 UTC on the last Sunday in October. 1970-01-01 was Thursday. */
static int eu_summer(uint32_t seconds)
{
    unsigned day = seconds / 86400u, year = 1970, jan = 0;
    for (;;) {
        unsigned days = 365u + (year % 4 == 0 && year != 2100);
        if (jan + days > day) break;
        jan += days;
        ++year;
    }
    unsigned march = jan + 89 + (year % 4 == 0 && year != 2100);
    unsigned oct = march + 214;
    march -= (march + 4) % 7;
    oct -= (oct + 4) % 7;
    unsigned hour = seconds / 3600u;
    return hour >= march * 24 + 1 && hour < oct * 24 + 1;
}

static void clock_format(void)
{
    if (!radio.clock_valid) {
        byte_copy(radio.hhmm, "--:--", 6);
        return;
    }
    unsigned minute = radio.clock_seconds / 60 % 1440;
    if (radio.clock.ntp) {
        int adjusted = (int)minute + radio.clock.offset + 1440;
        if (radio.clock.dst && eu_summer(radio.clock_seconds)) adjusted += 60;
        minute = (unsigned)adjusted % 1440;
    }
    format_time(radio.hhmm, minute / 60, minute % 60);
}

static int clock_tick(uint32_t now)
{
    if (!radio.clock_started) {
        radio.clock_started = 1;
        radio.clock_ms = now;
    }
    uint32_t elapsed = now - radio.clock_ms;
    if (elapsed < 1000) return 0;
    unsigned seconds = elapsed / 1000;
    radio.clock_ms += seconds * 1000;
    if (!radio.clock_valid) return 0;
    unsigned previous = radio.clock_seconds / 60;
    if (!radio.clock.ntp && seconds >= 86400u - radio.clock_seconds) radio.alarm_fired = 0;
    radio.clock_seconds += seconds;
    if (!radio.clock.ntp) radio.clock_seconds %= 86400;
    if (previous == radio.clock_seconds / 60) return 0;
    clock_format();
    int alarm = alarm_check();
    return alarm || radio.page == NX_NOW_PLAYING || radio.page == NX_CLOCK_MENU ||
           radio.page == NX_CLOCK_INFO;
}

int nx_clock_sync(unsigned unix_time)
{
    if (!radio.clock.ntp || unix_time < 1577836800u || unix_time >= 4102444800u) return 0;
    int crossed = radio.clock_valid && unix_time > radio.clock_seconds &&
                  unix_time - radio.clock_seconds <= 5 && unix_time / 60 != radio.clock_seconds / 60;
    radio.clock_seconds = unix_time;
    radio.clock_ms = radio.input_ms;
    radio.clock_valid = 1;
    clock_format();
    if (crossed) alarm_check();
    return 1;
}

int nx_clock_configure(const struct nx_clock_config *cfg, const char *time)
{
    if (!cfg || !clock_config_valid(cfg) || !time || length(time) != 5) return 0;
    int hour = clock_pair(time), minute = clock_pair(time + 3);
    if (!cfg->ntp) {
        if (time[2] != ':' || (unsigned)hour >= 24 || (unsigned)minute >= 60) return 0;
        radio.clock_seconds = (unsigned)(hour * 3600 + minute * 60);
        radio.clock_ms = radio.input_ms;
        radio.clock_valid = 1;
    } else {
        if (!same_text(time, "--:--") &&
            (time[2] != ':' || (unsigned)hour >= 24 || (unsigned)minute >= 60)) return 0;
        if (!radio.clock.ntp || !same_text(cfg->server, radio.clock.server)) radio.clock_valid = 0;
    }
    if (radio.clock.ntp != cfg->ntp) radio.alarm_date = radio.alarm_fired = 0;
    radio.clock = *cfg;
    clock_format();
    save();
    return 1;
}
