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
    nx_user_activity();
    set_runtime_volume((int)((first->volume * 45 + 50) / 100) - 60, 0);
    int before = nx_backlight_level();
    radio.alarm_active = 1;
    radio.alarm_brightness = (int)first->brightness;
    radio.alarm_started_ms = radio.input_ms;
    radio.alarm_duration_ms = first->duration * UINT32_C(60000);
    if (nx_backlight_level() != before) apply_brightness();
    if (!active_playback() || radio.active_station != first->station) {
        int clock_view = radio.page == NX_CLOCK_INFO;
        if (first->station == NX_ALARM_TONE_STATION) {
            play_alarm_tone();
            if (!clock_view) page(NX_NOW_PLAYING);
        } else {
            play(first->station);
            if (clock_view) page(NX_CLOCK_INFO);
        }
        radio.scene_start = 1;
    }
    radio.alarm_stream_request = first->station >= 0 ? radio.stream_request : 0;
    return 1;
}

static int alarm_expire(uint32_t now)
{
    if (!radio.alarm_active || !radio.alarm_duration_ms ||
        now - radio.alarm_started_ms < radio.alarm_duration_ms) return 0;
    dismiss_alarm();
    return 1;
}

enum { ALARM_ENABLE, ALARM_HOUR, ALARM_MINUTE, ALARM_STATION, ALARM_VOLUME,
       ALARM_BRIGHTNESS, ALARM_DURATION, ALARM_SAVE, ALARM_ITEMS };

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
        if (radio.page == NX_ALARM_EDIT && radio.alarm_editing) radio.alarm_editing = 0;
        else cancel_current();
        radio.alarm_digits = 0;
        return;
    }
    if (radio.page == NX_ALARMS) {
        if (adjust) radio.row = move(radio.row, NX_ALARM_COUNT, key);
        else if (choose) {
            radio.alarm_index = (unsigned)radio.row;
            radio.alarm_draft = radio.alarms[radio.alarm_index];
            if (radio.alarm_draft.station == -1)
                radio.alarm_draft.station = radio.count ? radio.station : NX_ALARM_TONE_STATION;
            radio.alarm_editing = radio.alarm_digits = 0;
            page(NX_ALARM_EDIT);
        }
        return;
    }
    struct nx_alarm *draft = &radio.alarm_draft;
    int row = radio.row;
    int hour = (int)(draft->minute / 60), minute = (int)(draft->minute % 60);
    if (row == ALARM_DURATION && key >= NX_DIGIT_0 && key <= NX_DIGIT_9) {
        unsigned value = (radio.alarm_digits ? draft->duration * 10 : 0) +
                         (unsigned)(key - NX_DIGIT_0);
        if (value <= NX_ALARM_MAX_DURATION_MINUTES) {
            draft->duration = value;
            radio.alarm_digits = radio.alarm_editing = 1;
        } else radio.message = NXL_INVALID;
        return;
    }
    if ((row == ALARM_HOUR || row == ALARM_MINUTE) && key >= NX_DIGIT_0 && key <= NX_DIGIT_9) {
        unsigned digit = (unsigned)(key - NX_DIGIT_0);
        unsigned value = radio.alarm_digits ? (unsigned)(row == ALARM_HOUR ? hour : minute) * 10 + digit : digit;
        if (value >= (row == ALARM_HOUR ? 24u : 60u)) {
            radio.message = NXL_INVALID;
            radio.alarm_digits = radio.alarm_editing = 0;
            return;
        }
        draft->minute = row == ALARM_HOUR ? value * 60 + (unsigned)minute :
                        (unsigned)hour * 60 + value;
        radio.alarm_digits = radio.alarm_editing = !radio.alarm_digits;
        if (!radio.alarm_digits && row == ALARM_HOUR) ++radio.row;
        return;
    }
    radio.alarm_digits = 0;
    if (radio.alarm_editing) {
        if (choose) radio.alarm_editing = 0;
        if (!adjust) return;
        switch (row) {
        case ALARM_HOUR: draft->minute = (unsigned)((hour + 24 + adjust) % 24 * 60 + minute); break;
        case ALARM_MINUTE: draft->minute = (unsigned)(hour * 60 + (minute + 60 + adjust) % 60); break;
        case ALARM_STATION: {
            int sources = radio.count + 1;
            int choice = draft->station >= 0 ? draft->station : radio.count;
            choice = (choice + sources + adjust) % sources;
            draft->station = choice == radio.count ? NX_ALARM_TONE_STATION : choice;
            break;
        }
        case ALARM_VOLUME:
            draft->volume = alarm_percent((int)draft->volume + adjust * 5);
            break;
        case ALARM_BRIGHTNESS:
            draft->brightness = alarm_percent((int)draft->brightness + adjust * 10);
            break;
        case ALARM_DURATION:
            if (adjust > 0 && draft->duration < NX_ALARM_MAX_DURATION_MINUTES) ++draft->duration;
            if (adjust < 0 && draft->duration) --draft->duration;
            break;
        }
    } else if (adjust) radio.row = move(row, ALARM_ITEMS, key);
    else if (choose) {
        if (row == ALARM_SAVE) {
            if (nx_alarm_configure(radio.alarm_index + 1, draft)) cancel_current();
            else radio.message = NXL_INVALID;
        } else if (row == ALARM_ENABLE) draft->enabled = !draft->enabled;
        else radio.alarm_editing = 1;
    }
}
