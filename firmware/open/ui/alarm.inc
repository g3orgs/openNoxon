/* Included by noxon_ui.c to share the station and clock state. */
static int alarm_valid(const struct nx_alarm *alarm, int stations_available)
{
    return alarm && (unsigned)alarm->enabled <= 1 && alarm->minute < 1440 &&
           alarm->volume <= 100 && alarm->brightness <= 100 &&
           alarm->duration <= NX_ALARM_MAX_DURATION_MINUTES &&
           (valid_alarm_source(alarm->station, stations_available) ||
            (!alarm->enabled && alarm->station == -1));
}

const struct nx_alarm *nx_alarm_at(unsigned slot)
{
    return slot && slot <= NX_ALARM_COUNT ? &radio.alarms[slot - 1] : 0;
}

static int same_alarm(const struct nx_alarm *a, const struct nx_alarm *b)
{
    return a->station == b->station && a->enabled == b->enabled && a->minute == b->minute &&
           a->volume == b->volume && a->brightness == b->brightness && a->duration == b->duration;
}

int nx_alarm_configure(unsigned slot, const struct nx_alarm *alarm)
{
    if (!nx_alarm_at(slot) || !alarm_valid(alarm, radio.count)) return 0;
    struct nx_alarm *saved = &radio.alarms[slot - 1];
    if (!same_alarm(saved, alarm)) {
        if (saved->minute != alarm->minute) radio.alarm_fired &= ~(1u << (slot - 1));
        *saved = *alarm;
        save();
    }
    return 1;
}

int nx_alarm_toggle(unsigned slot)
{
    const struct nx_alarm *saved = nx_alarm_at(slot);
    if (!saved || !valid_alarm_source(saved->station, radio.count)) return 0;
    struct nx_alarm alarm = *saved;
    alarm.enabled = !alarm.enabled;
    return nx_alarm_configure(slot, &alarm);
}

static int alarm_check(void)
{
    unsigned local = radio.clock_seconds / 60;
    if (radio.clock.ntp) {
        local = (unsigned)((int)local + radio.clock.offset +
                  (radio.clock.dst && eu_summer(radio.clock_seconds) ? 60 : 0));
        unsigned date = local / 1440;
        if (date > radio.alarm_date) {
            radio.alarm_date = date;
            radio.alarm_fired = 0;
        }
    }
    unsigned minute = local % 1440;
    const struct nx_alarm *first = 0;
    for (unsigned i = 0; i < NX_ALARM_COUNT; ++i) {
        const struct nx_alarm *alarm = &radio.alarms[i];
        unsigned flag = 1u << i;
        if (alarm->enabled && alarm->minute == minute && !(radio.alarm_fired & flag) &&
            valid_alarm_source(alarm->station, radio.count)) {
            radio.alarm_fired |= flag;
            if (!first) first = alarm;
        }
    }
    if (!first) return 0;
    int station = first->station;
    nx_user_activity();
    set_runtime_volume((int)((first->volume * 45 + 50) / 100) - 60, 0);
    int before = nx_backlight_level();
    radio.alarm_active = 1;
    radio.alarm_brightness = (int)first->brightness;
    radio.alarm_started_ms = radio.input_ms;
    radio.alarm_duration_ms = first->duration * UINT32_C(60000);
    if (nx_backlight_level() != before) apply_brightness();
    if (!active_playback() || radio.active_station != station) {
        int clock_view = radio.page == NX_CLOCK_INFO;
        if (station == NX_ALARM_TONE_STATION) {
            play_alarm_tone();
            if (!clock_view) page(NX_NOW_PLAYING);
        } else {
            play(station);
            if (clock_view) page(NX_CLOCK_INFO);
        }
        radio.scene_start = 1;
    }
    radio.alarm_stream_request = station >= 0 ? radio.stream_request : 0;
    return 1;
}

static int alarm_expire(uint32_t now)
{
    if (!radio.alarm_active || !radio.alarm_duration_ms ||
        now - radio.alarm_started_ms < radio.alarm_duration_ms) return 0;
    dismiss_alarm();
    return 1;
}

enum { ALARM_EDIT_IDLE_MS = 2000 };

static void alarm_set_number(struct nx_alarm *alarm, int row, unsigned value)
{
    if (row == ALARM_HOUR) alarm->minute = value * 60 + alarm->minute % 60;
    else if (row == ALARM_MINUTE) alarm->minute = alarm->minute / 60 * 60 + value;
    else alarm->duration = value;
}

static int alarm_default_source(void)
{
    return radio.count ? radio.station : NX_ALARM_TONE_STATION;
}

static struct nx_alarm alarm_edit_profile(void)
{
    struct nx_alarm alarm = radio.alarms[radio.alarm_index];
    const struct nx_alarm *draft = &radio.alarm_draft;
    unsigned changes = radio.alarm_changes;
    /* Keep updates to other fields made via the web while the editor is open. */
    if (changes & (1u << ALARM_HOUR)) alarm_set_number(&alarm, ALARM_HOUR, draft->minute / 60);
    if (changes & (1u << ALARM_MINUTE)) alarm_set_number(&alarm, ALARM_MINUTE, draft->minute % 60);
    if (changes & (1u << ALARM_STATION)) alarm.station = draft->station;
    if (changes & (1u << ALARM_VOLUME)) alarm.volume = draft->volume;
    if (changes & (1u << ALARM_BRIGHTNESS)) alarm.brightness = draft->brightness;
    if (changes & (1u << ALARM_DURATION)) alarm.duration = draft->duration;
    if (radio.alarm_digits) alarm_set_number(&alarm, radio.row, radio.alarm_number);
    return alarm;
}

static void alarm_edit_save(void)
{
    if (!radio.alarm_changes && !radio.alarm_digits) return;
    struct nx_alarm alarm = alarm_edit_profile();
    radio.alarm_changes = radio.alarm_digits = 0;
    nx_alarm_configure(radio.alarm_index + 1, &alarm);
}

static int alarm_edit_idle(uint32_t now)
{
    /* A single time digit can still be the start of a two-digit value. */
    if (radio.page != NX_ALARM_EDIT || (!radio.alarm_changes && !radio.alarm_digits) ||
        (radio.alarm_digits && radio.row != ALARM_DURATION) ||
        now - radio.alarm_changed_ms < ALARM_EDIT_IDLE_MS) return 0;
    alarm_edit_save();
    return 1;
}

static unsigned alarm_percent(int value)
{
    if (value < 0) return 0;
    if (value > 100) return 100;
    return (unsigned)value;
}

static void alarm_menu_key(int key)
{
    int choose = key == NX_OK || key == NX_PLAY || key == NX_RIGHT;
    int adjust = key == NX_UP ? 1 : key == NX_DOWN ? -1 : 0;
    if (key == NX_LEFT || key == NX_BACK) {
        if (radio.page == NX_ALARM_EDIT && radio.alarm_editing) {
            alarm_edit_save();
            radio.alarm_editing = 0;
        } else cancel_current();
        return;
    }
    if (radio.page == NX_ALARMS) {
        if (adjust) radio.row = move(radio.row, NX_ALARM_COUNT, key);
        else if (choose) {
            radio.alarm_index = (unsigned)radio.row;
            radio.alarm_editing = radio.alarm_digits = 0;
            page(NX_ALARM_EDIT);
        }
        return;
    }
    int row = radio.row;
    if ((row == ALARM_HOUR || row == ALARM_MINUTE || row == ALARM_DURATION) &&
        key >= NX_DIGIT_0 && key <= NX_DIGIT_9) {
        unsigned value = (radio.alarm_digits ? radio.alarm_number * 10 : 0) +
                         (unsigned)(key - NX_DIGIT_0);
        unsigned max = row == ALARM_DURATION ? NX_ALARM_MAX_DURATION_MINUTES :
                       row == ALARM_HOUR ? 23u : 59u;
        if (value > max) {
            radio.message = NXL_INVALID;
            radio.alarm_digits = radio.alarm_editing = 0;
            if (row == ALARM_MINUTE) radio.alarm_changes &= ~(1u << ALARM_HOUR);
            return;
        }
        int pair = radio.alarm_digits && row != ALARM_DURATION;
        radio.alarm_number = value;
        radio.alarm_changed_ms = radio.input_ms;
        radio.alarm_digits = radio.alarm_editing = 1;
        if (pair) {
            if (row == ALARM_HOUR) {
                /* The next two digits on the minute row complete HHMM. */
                radio.alarm_draft.minute = value * 60;
                radio.alarm_changes |= 1u << ALARM_HOUR;
                radio.alarm_digits = 0;
                ++radio.row;
            } else alarm_edit_save();
            radio.alarm_editing = 0;
        }
        return;
    }
    if (radio.alarm_editing) {
        if (choose) {
            alarm_edit_save();
            radio.alarm_editing = 0;
        }
        if (!adjust) return;
        struct nx_alarm before = alarm_edit_profile(), next = before;
        int hour = (int)(before.minute / 60), minute = (int)(before.minute % 60);
        switch (row) {
        case ALARM_HOUR: next.minute = (unsigned)((hour + 24 + adjust) % 24 * 60 + minute); break;
        case ALARM_MINUTE: next.minute = (unsigned)(hour * 60 + (minute + 60 + adjust) % 60); break;
        case ALARM_STATION: {
            int sources = radio.count + 1;
            int station = before.station == -1 ? alarm_default_source() : before.station;
            int choice = station >= 0 ? station : radio.count;
            choice = (choice + sources + adjust) % sources;
            next.station = choice == radio.count ? NX_ALARM_TONE_STATION : choice;
            break;
        }
        case ALARM_VOLUME:
            next.volume = alarm_percent((int)before.volume + adjust * 5);
            break;
        case ALARM_BRIGHTNESS:
            next.brightness = alarm_percent((int)before.brightness + adjust * 10);
            break;
        case ALARM_DURATION:
            if (adjust > 0 && before.duration < NX_ALARM_MAX_DURATION_MINUTES) ++next.duration;
            if (adjust < 0 && before.duration) --next.duration;
            break;
        }
        if (radio.alarm_digits || !same_alarm(&before, &next)) {
            radio.alarm_draft = next;
            radio.alarm_changes |= 1u << row;
            radio.alarm_changed_ms = radio.input_ms;
            radio.alarm_digits = 0;
        }
    } else if (adjust) {
        alarm_edit_save();
        radio.row = move(row, ALARM_ITEMS, key);
    } else if (choose) {
        if (row == ALARM_ENABLE) {
            struct nx_alarm alarm = alarm_edit_profile();
            alarm.enabled = !alarm.enabled;
            if (alarm.station == -1) alarm.station = alarm_default_source();
            nx_alarm_configure(radio.alarm_index + 1, &alarm);
        } else radio.alarm_editing = 1;
    }
}
