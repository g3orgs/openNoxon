/* The monotonic counter keeps idle time independent of the wall clock. */
enum { NX_SAVER_BYTES = 2 };
enum { SAVER_DELAY, SAVER_LIGHT, SAVER_APPLY, SAVER_ITEMS };

unsigned nx_saver_seconds(void)
{
    return radio.saver_seconds;
}

unsigned nx_saver_brightness(void)
{
    return radio.saver_brightness;
}

void nx_user_activity(void)
{
    radio.idle_since = radio.input_ms;
    radio.idle_started = 1;
    if (radio.saver_active) {
        int before = nx_backlight_level();
        radio.saver_active = 0;
        if (nx_backlight_level() != before) apply_brightness();
    }
}

int nx_set_saver_seconds(unsigned seconds)
{
    if (seconds > NX_SAVER_MAX_SECONDS) return 0;
    if (seconds != radio.saver_seconds) {
        radio.saver_seconds = seconds;
        save();
    }
    nx_user_activity();
    return 1;
}

int nx_set_saver_brightness(unsigned percent)
{
    if (percent > 100) return 0;
    nx_user_activity();
    if (percent != radio.saver_brightness) {
        radio.saver_brightness = percent;
        save();
    }
    return 1;
}

static int saver_tick(uint32_t now)
{
    if (!radio.idle_started) nx_user_activity();
    if (!radio.saver_seconds || radio.saver_active || radio.page == NX_STANDBY ||
        radio.page == NX_EDIT || radio.page == NX_ALARM_EDIT ||
        radio.page == NX_CLOCK_MENU || radio.page == NX_SAVER_MENU ||
        radio.page == NX_KEY_TEST || now - radio.idle_since < radio.saver_seconds * 1000)
        return 0;
    int before = nx_backlight_level();
    radio.saver_active = 1;
    int changed = nx_backlight_level() != before;
    if (changed) apply_brightness();
    if (radio.page != NX_CLOCK_INFO) {
        open_clock_view();
        changed = 1;
    }
    return changed;
}

static int saver_configured(void)
{
    return radio.saver_seconds || radio.saver_brightness != NX_SAVER_DEFAULT_BRIGHTNESS;
}

static void saver_encode(unsigned char *out)
{
    out[0] = (unsigned char)radio.saver_seconds;
    out[1] = (unsigned char)(radio.saver_seconds >> 8);
}

static int saver_decode(unsigned *seconds, const unsigned char *in)
{
    *seconds = in[0] | (unsigned)in[1] << 8;
    return *seconds <= NX_SAVER_MAX_SECONDS;
}

static void saver_restore(unsigned seconds, unsigned brightness)
{
    radio.saver_seconds = seconds;
    nx_user_activity();
    radio.idle_started = 0;
    radio.saver_brightness = brightness;
}
