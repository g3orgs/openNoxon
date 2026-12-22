/* The monotonic counter keeps idle time independent of the wall clock. */
enum { NX_SAVER_BYTES = 2 };

unsigned nx_saver_seconds(void)
{
    return radio.saver_seconds;
}

void nx_user_activity(void)
{
    radio.idle_since = radio.input_ms;
    radio.idle_started = 1;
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

static int saver_tick(uint32_t now)
{
    if (!radio.idle_started) nx_user_activity();
    if (!radio.saver_seconds || radio.page == NX_CLOCK_INFO || radio.page == NX_STANDBY ||
        radio.page == NX_EDIT || radio.page == NX_ALARM_EDIT ||
        radio.page == NX_CLOCK_MENU || radio.page == NX_SAVER_MENU ||
        radio.page == NX_KEY_TEST || now - radio.idle_since < radio.saver_seconds * 1000)
        return 0;
    open_clock_view();
    return 1;
}

static int saver_configured(void)
{
    return radio.saver_seconds != 0;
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

static void saver_restore(unsigned seconds)
{
    radio.saver_seconds = seconds;
    nx_user_activity();
}
