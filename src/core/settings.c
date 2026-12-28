#include "core/settings.h"

#include "core/atomic_io.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SETTINGS_MAGIC     "SPOTIPLAY_SET 1"
#define SETTINGS_MAX_BYTES (32U * 1024U)

static uint8_t clamp_u8(int v, int lo, int hi)
{
    if (v < lo) return (uint8_t)lo;
    if (v > hi) return (uint8_t)hi;
    return (uint8_t)v;
}

static uint16_t clamp_screen_off(int sec)
{
    static const uint16_t allowed[] = { 0, 30, 60, 120, 300, 600, 1800 };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (sec == (int)allowed[i])
            return allowed[i];
    }
    return 60;
}

static uint16_t clamp_auto_off(int min)
{
    static const uint16_t allowed[] = { 0, 5, 10, 15, 30, 60, 120 };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i) {
        if (min == (int)allowed[i])
            return allowed[i];
    }
    return 0;
}

static int16_t clamp_sleep_min(int min)
{
    if (min == SP_SLEEP_DUR_TRACK)
        return SP_SLEEP_DUR_TRACK;
    if (min <= 0)
        return SP_SLEEP_DUR_OFF;
    if (min > 120)
        return 120;
    return (int16_t)min;
}

void settings_init_defaults(sp_settings *s)
{
    if (!s)
        return;
    memset(s, 0, sizeof(*s));
    s->brightness = 0;
    s->screen_off_sec = 60; /* Default 1m per user approval. */
    s->rotation = SP_ROT_0;
    s->sleep_minutes = SP_SLEEP_DUR_OFF;
    s->sleep_action = SP_SLEEP_ACT_PAUSE;
    s->auto_off_min = 0;
    s->play_mode = SP_PLAY_IN_ORDER;
    s->resume_mode = SP_RESUME_EXACT;
    s->gapless = 1;
    s->max_volume = 100;
    s->balance = 0;
    s->dac_filter = 0;
    s->dre_enabled = 0;
    s->rescan_on_launch = 0;
    s->eq_active_id = SP_EQ_OFF_ID;
    s->btn_play_1 = SP_BTN_PLAY_PAUSE;
    s->btn_play_2 = SP_BTN_NEXT;
    s->btn_play_3 = SP_BTN_PREV;
    s->btn_volup_1 = SP_BTN_VOL_UP;
    s->btn_volup_2 = SP_BTN_NONE;
    s->btn_voldn_1 = SP_BTN_VOL_DOWN;
    s->btn_voldn_2 = SP_BTN_NONE;
}

const char *settings_btn_action_label(sp_btn_action act)
{
    static const char *const k_labels[SP_BTN_ACTION_COUNT] = {
        "None",
        "Play/Pause",
        "Next track",
        "Prev track",
        "Vol +1",
        "Vol -1",
        "Vol +5",
        "Vol -5",
        "Like/Unlike",
        "Shuffle",
        "Screen off",
        "Mute",
    };
    return (unsigned int)act < (unsigned int)SP_BTN_ACTION_COUNT ? k_labels[act] : "None";
}

static uint8_t clamp_btn_action(int v, uint8_t def)
{
    if (v < 0 || v >= (int)SP_BTN_ACTION_COUNT)
        return def;
    return (uint8_t)v;
}

void settings_reset_keep_volume_limit(sp_settings *s)
{
    if (!s)
        return;
    uint8_t saved_max = clamp_u8(s->max_volume, (int)SP_MAX_VOL_MIN, (int)SP_MAX_VOL_MAX);
    settings_init_defaults(s);
    s->max_volume = saved_max;
}

void settings_migrate_legacy(sp_settings *s, const sp_eq_store *legacy_eq,
                             bool legacy_shuffle, sp_repeat_mode legacy_repeat)
{
    if (!s)
        return;
    settings_init_defaults(s);
    if (legacy_eq) {
        s->eq_active_id = legacy_eq->active_id;
        s->dac_filter = legacy_eq->dac_filter < SP_EQ_FILTER_COUNT ? legacy_eq->dac_filter : 0;
        s->dre_enabled = legacy_eq->dre_enabled ? 1U : 0U;
        if (legacy_eq->brightness >= SP_BRIGHTNESS_MIN && legacy_eq->brightness <= SP_BRIGHTNESS_MAX)
            s->brightness = legacy_eq->brightness;
        else
            s->brightness = 0;
        s->max_volume = clamp_u8(legacy_eq->max_volume, (int)SP_MAX_VOL_MIN, (int)SP_MAX_VOL_MAX);
    }
    s->play_mode = (uint8_t)settings_play_mode_pack(legacy_shuffle, legacy_repeat, false);
}

void settings_play_mode_unpack(sp_play_mode mode, bool *out_shuffle,
                               sp_repeat_mode *out_repeat, bool *out_play_once)
{
    bool shuf = false;
    sp_repeat_mode rep = SP_REPEAT_OFF;
    bool once = false;
    switch (mode) {
    case SP_PLAY_SHUFFLE:    shuf = true; break;
    case SP_PLAY_REPEAT_ONE: rep = SP_REPEAT_ONE; break;
    case SP_PLAY_REPEAT_ALL: rep = SP_REPEAT_ALL; break;
    case SP_PLAY_ONCE:       once = true; break;
    default:                 break;
    }
    if (out_shuffle)   *out_shuffle = shuf;
    if (out_repeat)    *out_repeat = rep;
    if (out_play_once) *out_play_once = once;
}

sp_play_mode settings_play_mode_pack(bool shuffle, sp_repeat_mode repeat, bool play_once)
{
    if (play_once)
        return SP_PLAY_ONCE;
    if (repeat == SP_REPEAT_ONE)
        return SP_PLAY_REPEAT_ONE;
    if (repeat == SP_REPEAT_ALL)
        return SP_PLAY_REPEAT_ALL;
    if (shuffle)
        return SP_PLAY_SHUFFLE;
    return SP_PLAY_IN_ORDER;
}

int settings_save(const sp_settings *s, const char *path)
{
    if (!s || !path || !path[0])
        return -EINVAL;
    char buf[1024];
    int n = snprintf(buf, sizeof(buf),
                     SETTINGS_MAGIC "\n"
                     "BRIGHTNESS\t%u\n"
                     "SCREEN_OFF_S\t%u\n"
                     "ROTATION\t%u\n"
                     "SLEEP_MIN\t%d\n"
                     "SLEEP_ACTION\t%u\n"
                     "AUTO_OFF_MIN\t%u\n"
                     "PLAY_MODE\t%u\n"
                     "RESUME_MODE\t%u\n"
                     "GAPLESS\t%u\n"
                     "MAX_VOL\t%u\n"
                     "BALANCE\t%d\n"
                     "DAC_FILTER\t%u\n"
                     "DRE\t%u\n"
                     "RESCAN_LAUNCH\t%u\n"
                     "EQ_ACTIVE_ID\t%u\n"
                     "BTN_PLAY_1\t%u\n"
                     "BTN_PLAY_2\t%u\n"
                     "BTN_PLAY_3\t%u\n"
                     "BTN_VOLUP_1\t%u\n"
                     "BTN_VOLUP_2\t%u\n"
                     "BTN_VOLDN_1\t%u\n"
                     "BTN_VOLDN_2\t%u\n",
                     (unsigned int)s->brightness,
                     (unsigned int)s->screen_off_sec,
                     (unsigned int)(s->rotation <= SP_ROT_270 ? s->rotation : SP_ROT_0),
                     (int)clamp_sleep_min(s->sleep_minutes),
                     (unsigned int)(s->sleep_action ? 1U : 0U),
                     (unsigned int)s->auto_off_min,
                     (unsigned int)(s->play_mode <= SP_PLAY_ONCE ? s->play_mode : SP_PLAY_IN_ORDER),
                     (unsigned int)(s->resume_mode ? 1U : 0U),
                     (unsigned int)(s->gapless ? 1U : 0U),
                     (unsigned int)clamp_u8(s->max_volume, (int)SP_MAX_VOL_MIN, (int)SP_MAX_VOL_MAX),
                     (int)(s->balance < SP_BALANCE_MIN ? SP_BALANCE_MIN :
                           (s->balance > SP_BALANCE_MAX ? SP_BALANCE_MAX : s->balance)),
                     (unsigned int)(s->dac_filter < SP_EQ_FILTER_COUNT ? s->dac_filter : 0U),
                     (unsigned int)(s->dre_enabled ? 1U : 0U),
                     (unsigned int)(s->rescan_on_launch ? 1U : 0U),
                     (unsigned int)s->eq_active_id,
                     (unsigned int)clamp_btn_action(s->btn_play_1, SP_BTN_PLAY_PAUSE),
                     (unsigned int)clamp_btn_action(s->btn_play_2, SP_BTN_NEXT),
                     (unsigned int)clamp_btn_action(s->btn_play_3, SP_BTN_PREV),
                     (unsigned int)clamp_btn_action(s->btn_volup_1, SP_BTN_VOL_UP),
                     (unsigned int)clamp_btn_action(s->btn_volup_2, SP_BTN_NONE),
                     (unsigned int)clamp_btn_action(s->btn_voldn_1, SP_BTN_VOL_DOWN),
                     (unsigned int)clamp_btn_action(s->btn_voldn_2, SP_BTN_NONE));
    if (n < 0 || (size_t)n >= sizeof(buf))
        return -EIO;
    return atomic_write_file(path, buf, (size_t)n);
}

int settings_load(sp_settings *s, const char *path)
{
    if (!s || !path || !path[0])
        return -EINVAL;
    settings_init_defaults(s);

    size_t len = 0;
    char *buf = read_entire_file(path, SETTINGS_MAX_BYTES, &len);
    if (!buf)
        return -ENOENT;

    char *cur = buf;
    char *nl = strchr(cur, '\n');
    if (nl) *nl = '\0';
    size_t hl = strlen(cur);
    if (hl > 0 && cur[hl - 1] == '\r') cur[hl - 1] = '\0';
    if (strcmp(cur, SETTINGS_MAGIC) != 0) {
        free(buf);
        return -EINVAL;
    }

    cur = nl ? nl + 1 : NULL;
    while (cur && *cur) {
        nl = strchr(cur, '\n');
        if (nl) *nl = '\0';
        size_t l = strlen(cur);
        if (l > 0 && cur[l - 1] == '\r') cur[l - 1] = '\0';

        char *tab = strchr(cur, '\t');
        if (tab) {
            *tab = '\0';
            const char *k = cur;
            const char *v = tab + 1;
            int iv = (int)strtol(v, NULL, 10);
            unsigned long uv = strtoul(v, NULL, 10);

            if (strcmp(k, "BRIGHTNESS") == 0) {
                s->brightness = (iv == 0) ? 0U : clamp_u8(iv, (int)SP_BRIGHTNESS_MIN, (int)SP_BRIGHTNESS_MAX);
            } else if (strcmp(k, "SCREEN_OFF_S") == 0) {
                s->screen_off_sec = clamp_screen_off(iv);
            } else if (strcmp(k, "ROTATION") == 0) {
                s->rotation = clamp_u8(iv, SP_ROT_0, SP_ROT_270);
            } else if (strcmp(k, "SLEEP_MIN") == 0) {
                /* Runtime sleep timer isn't kept armed across reboots, or load as off/value.
                 * Keep value saved so user preference is inspectable; ui_init resets deadline safely. */
                s->sleep_minutes = SP_SLEEP_DUR_OFF;
                (void)clamp_sleep_min(iv);
            } else if (strcmp(k, "SLEEP_ACTION") == 0) {
                s->sleep_action = (iv != 0) ? SP_SLEEP_ACT_POWEROFF : SP_SLEEP_ACT_PAUSE;
            } else if (strcmp(k, "AUTO_OFF_MIN") == 0) {
                s->auto_off_min = clamp_auto_off(iv);
            } else if (strcmp(k, "PLAY_MODE") == 0) {
                s->play_mode = clamp_u8(iv, SP_PLAY_IN_ORDER, SP_PLAY_ONCE);
            } else if (strcmp(k, "RESUME_MODE") == 0) {
                s->resume_mode = (iv != 0) ? SP_RESUME_START : SP_RESUME_EXACT;
            } else if (strcmp(k, "GAPLESS") == 0) {
                s->gapless = (iv != 0) ? 1U : 0U;
            } else if (strcmp(k, "MAX_VOL") == 0) {
                s->max_volume = clamp_u8(iv, (int)SP_MAX_VOL_MIN, (int)SP_MAX_VOL_MAX);
            } else if (strcmp(k, "BALANCE") == 0) {
                s->balance = (int8_t)(iv < SP_BALANCE_MIN ? SP_BALANCE_MIN :
                                      (iv > SP_BALANCE_MAX ? SP_BALANCE_MAX : iv));
            } else if (strcmp(k, "DAC_FILTER") == 0) {
                s->dac_filter = clamp_u8(iv, 0, (int)SP_EQ_FILTER_COUNT - 1);
            } else if (strcmp(k, "DRE") == 0) {
                s->dre_enabled = (iv != 0) ? 1U : 0U;
            } else if (strcmp(k, "RESCAN_LAUNCH") == 0) {
                s->rescan_on_launch = (iv != 0) ? 1U : 0U;
            } else if (strcmp(k, "EQ_ACTIVE_ID") == 0) {
                s->eq_active_id = (uint32_t)uv;
            } else if (strcmp(k, "BTN_PLAY_1") == 0) {
                s->btn_play_1 = clamp_btn_action(iv, SP_BTN_PLAY_PAUSE);
            } else if (strcmp(k, "BTN_PLAY_2") == 0) {
                s->btn_play_2 = clamp_btn_action(iv, SP_BTN_NEXT);
            } else if (strcmp(k, "BTN_PLAY_3") == 0) {
                s->btn_play_3 = clamp_btn_action(iv, SP_BTN_PREV);
            } else if (strcmp(k, "BTN_VOLUP_1") == 0) {
                s->btn_volup_1 = clamp_btn_action(iv, SP_BTN_VOL_UP);
            } else if (strcmp(k, "BTN_VOLUP_2") == 0) {
                s->btn_volup_2 = clamp_btn_action(iv, SP_BTN_NONE);
            } else if (strcmp(k, "BTN_VOLDN_1") == 0) {
                s->btn_voldn_1 = clamp_btn_action(iv, SP_BTN_VOL_DOWN);
            } else if (strcmp(k, "BTN_VOLDN_2") == 0) {
                s->btn_voldn_2 = clamp_btn_action(iv, SP_BTN_NONE);
            }
        }
        cur = nl ? nl + 1 : NULL;
    }

    free(buf);
    return 0;
}
