#include "core/eq.h"
#include "core/player_logic.h"
#include "core/settings.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int check(int cond, const char *msg)
{
    if (!cond) {
        fprintf(stderr, "FAIL [settings]: %s\n", msg);
        return 1;
    }
    return 0;
}

int run_settings_tests(void)
{
    int fails = 0;

    /* 1. Defaults match approved decisions. */
    sp_settings s;
    settings_init_defaults(&s);
    fails += check(s.screen_off_sec == 60, "default screen-off is 60s (1m)");
    fails += check(s.rotation == SP_ROT_0, "default rotation is 0 (current look)");
    fails += check(s.sleep_action == SP_SLEEP_ACT_PAUSE, "default sleep action is Pause");
    fails += check(s.auto_off_min == 0, "default auto power-off is Off");
    fails += check(s.play_mode == SP_PLAY_IN_ORDER, "default play mode is In order");
    fails += check(s.resume_mode == SP_RESUME_EXACT, "default resume is exact position");
    fails += check(s.gapless == 1, "default gapless is On");
    fails += check(s.max_volume == 100, "default max_volume is 100");
    fails += check(s.balance == 0, "default balance is center");
    fails += check(s.rescan_on_launch == 0, "default rescan on launch is Off");

    /* 2. Save/load atomic round-trip & clamping. */
    s.brightness = 55;
    s.screen_off_sec = 300;
    s.rotation = SP_ROT_270;
    s.sleep_action = SP_SLEEP_ACT_POWEROFF;
    s.auto_off_min = 30;
    s.play_mode = SP_PLAY_ONCE;
    s.resume_mode = SP_RESUME_START;
    s.gapless = 0;
    s.max_volume = 75;
    s.balance = -7;
    s.dac_filter = 4;
    s.dre_enabled = 1;
    s.rescan_on_launch = 1;
    s.eq_active_id = 14;

    const char *path = "/tmp/spotiplay_settings_test.dat";
    fails += check(settings_save(&s, path) == 0, "save settings.dat");

    sp_settings loaded;
    fails += check(settings_load(&loaded, path) == 0, "load settings.dat");
    unlink(path);
    fails += check(loaded.brightness == 55, "round-trip brightness");
    fails += check(loaded.screen_off_sec == 300, "round-trip screen_off_sec");
    fails += check(loaded.rotation == SP_ROT_270, "round-trip rotation");
    fails += check(loaded.sleep_action == SP_SLEEP_ACT_POWEROFF, "round-trip sleep_action");
    fails += check(loaded.auto_off_min == 30, "round-trip auto_off_min");
    fails += check(loaded.play_mode == SP_PLAY_ONCE, "round-trip play_mode");
    fails += check(loaded.resume_mode == SP_RESUME_START, "round-trip resume_mode");
    fails += check(loaded.gapless == 0, "round-trip gapless");
    fails += check(loaded.max_volume == 75, "round-trip max_volume");
    fails += check(loaded.balance == -7, "round-trip balance");
    fails += check(loaded.dac_filter == 4, "round-trip dac_filter");
    fails += check(loaded.dre_enabled == 1, "round-trip dre");
    fails += check(loaded.rescan_on_launch == 1, "round-trip rescan_on_launch");
    fails += check(loaded.eq_active_id == 14, "round-trip eq_active_id");

    /* 3. Reset keeps volume limit (max_volume) per approved change #1. */
    settings_reset_keep_volume_limit(&loaded);
    fails += check(loaded.max_volume == 75, "reset KEEPS volume limit");
    fails += check(loaded.brightness == 0, "reset clears brightness");
    fails += check(loaded.screen_off_sec == 60, "reset restores screen-off 1m");
    fails += check(loaded.rotation == SP_ROT_0, "reset restores rotation 0");
    fails += check(loaded.balance == 0, "reset restores balance center");
    fails += check(loaded.dac_filter == 0, "reset restores filter 0");
    fails += check(loaded.dre_enabled == 0, "reset restores DRE off");
    fails += check(loaded.eq_active_id == SP_EQ_OFF_ID, "reset restores EQ Off");

    /* 4. Legacy migration from eq.dat + state.dat. */
    sp_eq_store eq;
    eq_store_init(&eq);
    eq.active_id = 105;
    eq.dac_filter = 2;
    eq.dre_enabled = 1;
    eq.brightness = 48;
    eq.max_volume = 85;
    sp_settings mig;
    settings_migrate_legacy(&mig, &eq, true, SP_REPEAT_OFF);
    fails += check(mig.eq_active_id == 105, "migrated active EQ ID");
    fails += check(mig.dac_filter == 2, "migrated filter");
    fails += check(mig.dre_enabled == 1, "migrated DRE");
    fails += check(mig.brightness == 48, "migrated brightness");
    fails += check(mig.max_volume == 85, "migrated max_volume");
    fails += check(mig.play_mode == SP_PLAY_SHUFFLE, "migrated shuffle play mode");

    /* 5. Channel balance invariant: NEVER louder than set volume across all inputs. */
    for (unsigned int vol = 0; vol <= 100; ++vol) {
        unsigned int base = player_volume_to_attenuation(vol);
        for (int bal = -12; bal <= 12; ++bal) {
            unsigned int al = 0, ar = 0;
            player_volume_balance_attenuation(vol, bal, &al, &ar);
            fails += check(al >= base && ar >= base, "balance never louder than set volume");
            fails += check(al <= 255U && ar <= 255U, "balance clamped <= 255");
            if (vol == 0)
                fails += check(al == 255U && ar == 255U, "vol 0 stays muted");
            else if (bal < 0)
                fails += check(al == base && ar >= base, "left bias attenuates right only");
            else if (bal > 0)
                fails += check(ar == base && al >= base, "right bias attenuates left only");
            else
                fails += check(al == base && ar == base, "center balance matches base");
        }
    }

    /* 6. Play-once mode stops at EOF on auto-advance. */
    sp_player_logic pl;
    player_logic_init(&pl, 5);
    player_logic_select(&pl, 1, 222);
    pl.play_once = true;
    size_t next = 99;
    fails += check(player_logic_next(&pl, true, &next) == SP_NAV_NONE, "play_once stops at EOF");
    fails += check(player_logic_next(&pl, false, &next) == SP_NAV_TRACK && next == 2,
                   "manual next still works in play_once");
    player_logic_free(&pl);

    /* 7. Play mode pack/unpack round-trip. */
    bool sh = false, once = false;
    sp_repeat_mode rep = SP_REPEAT_OFF;
    settings_play_mode_unpack(SP_PLAY_ONCE, &sh, &rep, &once);
    fails += check(!sh && rep == SP_REPEAT_OFF && once, "unpack play_once");
    fails += check(settings_play_mode_pack(sh, rep, once) == SP_PLAY_ONCE, "pack play_once");

    /* 8. Customizable button assignments: defaults, round-trip, reset, legacy backward compat. */
    sp_settings bs;
    settings_init_defaults(&bs);
    fails += check(bs.btn_play_1 == SP_BTN_PLAY_PAUSE, "default play 1x");
    fails += check(bs.btn_play_2 == SP_BTN_NEXT, "default play 2x");
    fails += check(bs.btn_play_3 == SP_BTN_PREV, "default play 3x");
    fails += check(bs.btn_volup_1 == SP_BTN_VOL_UP, "default vol+ 1x");
    fails += check(bs.btn_volup_2 == SP_BTN_NONE, "default vol+ 2x is None (instant)");
    fails += check(bs.btn_voldn_1 == SP_BTN_VOL_DOWN, "default vol- 1x");
    fails += check(bs.btn_voldn_2 == SP_BTN_NONE, "default vol- 2x is None (instant)");

    bs.btn_play_1 = SP_BTN_TOGGLE_LIKE;
    bs.btn_play_2 = SP_BTN_SCREEN_OFF;
    bs.btn_play_3 = SP_BTN_MUTE_TOGGLE;
    bs.btn_volup_2 = SP_BTN_NEXT;
    bs.btn_voldn_2 = SP_BTN_PREV;
    fails += check(settings_save(&bs, path) == 0, "save button assignments");
    sp_settings bl;
    fails += check(settings_load(&bl, path) == 0, "load button assignments");
    unlink(path);
    fails += check(bl.btn_play_1 == SP_BTN_TOGGLE_LIKE, "round-trip play 1x");
    fails += check(bl.btn_play_2 == SP_BTN_SCREEN_OFF, "round-trip play 2x");
    fails += check(bl.btn_play_3 == SP_BTN_MUTE_TOGGLE, "round-trip play 3x");
    fails += check(bl.btn_volup_2 == SP_BTN_NEXT, "round-trip vol+ 2x");
    fails += check(bl.btn_voldn_2 == SP_BTN_PREV, "round-trip vol- 2x");

    settings_reset_keep_volume_limit(&bl);
    fails += check(bl.btn_play_1 == SP_BTN_PLAY_PAUSE && bl.btn_volup_2 == SP_BTN_NONE,
                   "reset restores default button assignments");

    /* Older settings.dat without BTN_* keys preserves defaults cleanly. */
    FILE *old_fp = fopen(path, "wb");
    if (old_fp) {
        fputs("SPOTIPLAY_SET 1\nMAX_VOL\t80\n", old_fp);
        fclose(old_fp);
        sp_settings legacy;
        fails += check(settings_load(&legacy, path) == 0, "load older settings.dat");
        unlink(path);
        fails += check(legacy.max_volume == 80, "older settings.dat keeps max_volume");
        fails += check(legacy.btn_play_1 == SP_BTN_PLAY_PAUSE && legacy.btn_volup_2 == SP_BTN_NONE,
                       "older settings.dat keeps button defaults");
    }

    return fails;
}
