/*
 * Host-side tests for common/remap.c (runs on the PC, not the PSP).
 *   gcc -std=c99 -Wall -Wextra -o test_remap tests/test_remap.c common/remap.c && ./test_remap
 */
#include <stdio.h>
#include <string.h>

#include "../common/remap.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static RmProfile parse(const char *text)
{
    RmProfile p;
    rm_profile_parse(&p, text, (int)strlen(text));
    return p;
}

static rm_u32 apply(const char *profile_text, rm_u32 raw)
{
    RmProfile p = parse(profile_text);
    RmTable t;
    rm_table_build(&t, &p);
    return rm_table_apply(&t, raw);
}

static void test_parse_buttons(void)
{
    int ok;
    CHECK(rm_parse_buttons("Triangle", 8, &ok) == RM_TRIANGLE && ok);
    CHECK(rm_parse_buttons(" cross + circle ", 16, &ok) == (RM_CROSS | RM_CIRCLE) && ok);
    CHECK(rm_parse_buttons("None", 4, &ok) == 0 && ok);
    CHECK(rm_parse_buttons("LTrigger", 8, &ok) == RM_LTRIGGER && ok);
    rm_parse_buttons("Bogus", 5, &ok);
    CHECK(!ok);

    char buf[64];
    rm_format_buttons(RM_CROSS | RM_UP, buf, sizeof(buf));
    CHECK(strcmp(buf, "Up + Cross") == 0);
    rm_format_buttons(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "None") == 0);
    rm_format_buttons(RM_CROSS | RM_UP, buf, 5); /* truncation */
    CHECK(strcmp(buf, "Up +") == 0);
}

static void test_identity(void)
{
    RmProfile p = parse("# empty\n\n");
    CHECK(rm_profile_is_default(&p));
    RmTable t;
    rm_table_build(&t, &p);
    CHECK(t.count == 0 && t.sources == 0);
    CHECK(rm_table_apply(&t, RM_CROSS | RM_UP) == (RM_CROSS | RM_UP));
    /* System buttons never leak to the game. */
    CHECK(rm_table_apply(&t, RM_VOLUP | RM_CROSS) == RM_CROSS);
}

static void test_swap(void)
{
    const char *swap = "Cross = Circle\r\nCircle = Cross\r\n";
    CHECK(apply(swap, RM_CROSS) == RM_CIRCLE);
    CHECK(apply(swap, RM_CIRCLE) == RM_CROSS);
    CHECK(apply(swap, RM_CROSS | RM_CIRCLE) == (RM_CROSS | RM_CIRCLE));
    CHECK(apply(swap, RM_UP | RM_CROSS) == (RM_UP | RM_CIRCLE));
}

static void test_system_source(void)
{
    const char *vol = "VolUp = Triangle\n";
    CHECK(apply(vol, RM_VOLUP) == RM_TRIANGLE);
    CHECK(apply(vol, RM_TRIANGLE) == RM_TRIANGLE); /* Triangle still works */
    CHECK(apply(vol, RM_VOLDOWN) == 0);
    /* Stick directions are valid targets, system buttons aren't. */
    CHECK(apply("VolUp = StickLeft\n", RM_VOLUP) == RM_STICK_LEFT);
    CHECK(apply("Cross = VolUp\n", RM_CROSS) == 0);
}

static void test_disable_and_combo(void)
{
    CHECK(apply("Select = None\n", RM_SELECT | RM_START) == RM_START);
    CHECK(apply("R = Cross + Square\n", RM_RTRIGGER) == (RM_CROSS | RM_SQUARE));
    /* Unknown target names leave the button unchanged rather than disabling it. */
    CHECK(apply("Cross = Banana\n", RM_CROSS) == RM_CROSS);
    /* Comments and junk lines are ignored. */
    CHECK(apply("; c\n# c\njunk\nL = R\n", RM_LTRIGGER) == RM_RTRIGGER);
}

static void test_negative_logic(void)
{
    /* Hooks invert for the Negative APIs; make sure the round trip holds. */
    RmProfile p = parse("Cross = Circle\nCircle = Cross\n");
    RmTable t;
    rm_table_build(&t, &p);
    rm_u32 neg = ~(rm_u32)RM_CROSS;
    rm_u32 out = ~rm_table_apply(&t, ~neg);
    CHECK(out == ~(rm_u32)RM_CIRCLE);
}

static void test_titles(void)
{
    const char *titles =
        "# Remapper\n"
        "ULUS10013 = Lumines swap\n"
        "PSP/GAME/CaveStory = Cave Story\r\n"
        "SLUS00594=Classic\n";
    char name[RM_NAME_MAX];

    CHECK(rm_titles_find(titles, (int)strlen(titles), "ULUS10013", name, sizeof(name)));
    CHECK(strcmp(name, "Lumines swap") == 0);

    char key[RM_KEY_MAX] = "ms0:/PSP/GAME/CAVESTORY/";
    /* Keys from the plugin have the device stripped before normalizing. */
    strcpy(key, "/psp/game/cavestory/");
    rm_key_normalize(key);
    CHECK(strcmp(key, "PSP/GAME/CAVESTORY") == 0);
    CHECK(rm_titles_find(titles, (int)strlen(titles), key, name, sizeof(name)));
    CHECK(strcmp(name, "Cave Story") == 0);

    CHECK(rm_titles_find(titles, (int)strlen(titles), "SLUS00594", name, sizeof(name)));
    CHECK(strcmp(name, "Classic") == 0);
    CHECK(!rm_titles_find(titles, (int)strlen(titles), "ULES00001", name, sizeof(name)));
    CHECK(!rm_titles_find("", 0, "ULUS10013", name, sizeof(name)));
}

static void test_stick(void)
{
    /* Stick right -> R, past 0.5. */
    RmProfile p = parse("StickRight = R\nStickThreshold = 0.5\n");
    CHECK(p.threshold == 50);
    RmTable t;
    rm_table_build(&t, &p);
    CHECK(t.stick_sources == RM_STICK_RIGHT && t.stick_targets == 0);

    CHECK(rm_stick_dirs(128, 128, 50, 0) == 0);
    CHECK(rm_stick_dirs(128 + 60, 128, 50, 0) == 0);            /* 0.47: below */
    CHECK(rm_stick_dirs(128 + 64, 128, 50, 0) == RM_STICK_RIGHT); /* 0.50 */
    /* Hysteresis: once on, stays on down to 0.40. */
    CHECK(rm_stick_dirs(128 + 55, 128, 50, RM_STICK_RIGHT) == RM_STICK_RIGHT);
    CHECK(rm_stick_dirs(128 + 45, 128, 50, RM_STICK_RIGHT) == 0);
    CHECK(rm_stick_dirs(0, 255, 50, 0) == (RM_STICK_LEFT | RM_STICK_DOWN));

    rm_u32 raw = RM_CROSS | rm_stick_dirs(255, 128, t.threshold, 0), forced;
    rm_u32 out = rm_table_apply_ex(&t, raw, &forced) & RM_REAL_BUTTONS;
    CHECK(out == (RM_CROSS | RM_RTRIGGER) && forced == 0);

    /* Pushing right no longer moves the stick right; left still does. */
    unsigned char lx = 255, ly = 100;
    rm_stick_output(&t, 0, &lx, &ly);
    CHECK(lx == 128 && ly == 100);
    lx = 10;
    rm_stick_output(&t, 0, &lx, &ly);
    CHECK(lx == 10);

    /* Cross -> full stick right; Square -> up. */
    p = parse("Cross = StickRight\nSquare = StickUp\n");
    rm_table_build(&t, &p);
    CHECK(t.stick_targets == (RM_STICK_RIGHT | RM_STICK_UP) && t.stick_sources == 0);
    out = rm_table_apply_ex(&t, RM_CROSS, &forced) & RM_REAL_BUTTONS;
    CHECK(out == 0 && forced == RM_STICK_RIGHT);
    lx = 128; ly = 140;
    rm_stick_output(&t, forced, &lx, &ly);
    CHECK(lx == 255 && ly == 140);
    rm_table_apply_ex(&t, RM_CROSS | RM_SQUARE, &forced);
    lx = 128; ly = 128;
    rm_stick_output(&t, forced, &lx, &ly);
    CHECK(lx == 218 && ly == 38);
    forced = RM_STICK_LEFT;
    rm_stick_output(&t, forced, &lx, &ly);
    CHECK(lx == 0);

    /* Identity stick directions aren't "forced". */
    p = parse("Cross = Circle\n");
    rm_table_build(&t, &p);
    rm_table_apply_ex(&t, RM_STICK_LEFT, &forced);
    CHECK(forced == 0 && t.stick_sources == 0);

    char buf[8];
    CHECK(rm_parse_threshold("0.5", 3) == 50);
    CHECK(rm_parse_threshold("0.35", 4) == 35);
    CHECK(rm_parse_threshold(".25", 3) == 25);
    CHECK(rm_parse_threshold("1", 1) == RM_THRESHOLD_MAX);
    CHECK(rm_parse_threshold("0", 1) == RM_THRESHOLD_MIN);
    CHECK(rm_parse_threshold("abc", 3) == -1);
    CHECK(rm_parse_threshold("2.0", 3) == -1);
    rm_format_threshold(5, buf, sizeof(buf));
    CHECK(strcmp(buf, "0.05") == 0);
    rm_format_threshold(50, buf, sizeof(buf));
    CHECK(strcmp(buf, "0.50") == 0);
    rm_format_buttons(RM_STICK_LEFT | RM_CROSS, buf, sizeof(buf));

    /* Default threshold is 0.20, with hysteresis down to 0.10. */
    p = parse("StickRight = R\n");
    CHECK(p.threshold == 20 && RM_THRESHOLD_DEFAULT == 20);
    CHECK(rm_stick_dirs(128 + 24, 128, p.threshold, 0) == 0);              /* 0.19 */
    CHECK(rm_stick_dirs(128 + 26, 128, p.threshold, 0) == RM_STICK_RIGHT); /* 0.20 */
    CHECK(rm_stick_dirs(128 + 14, 128, p.threshold, RM_STICK_RIGHT) == RM_STICK_RIGHT);
    CHECK(rm_stick_dirs(128 + 12, 128, p.threshold, RM_STICK_RIGHT) == 0);
}

static void test_chord(void)
{
    RmProfile p = parse("Triangle = R > Circle\nCross = Square + L\nSquare = None > Up\n");
    CHECK(p.target[rm_button_index(RM_TRIANGLE)] == RM_RTRIGGER);
    CHECK(p.then[rm_button_index(RM_TRIANGLE)] == RM_CIRCLE);
    CHECK(p.then[rm_button_index(RM_CROSS)] == 0);
    CHECK(p.target[rm_button_index(RM_SQUARE)] == RM_UP && p.then[rm_button_index(RM_SQUARE)] == 0);
    CHECK(!rm_profile_is_default(&p));

    char buf[64];
    rm_format_target(RM_RTRIGGER, RM_CIRCLE, " > ", buf, sizeof(buf));
    CHECK(strcmp(buf, "R > Circle") == 0);
    rm_format_target(RM_RTRIGGER, 0, " > ", buf, sizeof(buf));
    CHECK(strcmp(buf, "R") == 0);
    /* Round trip through the file format. */
    RmProfile q = parse("Triangle = R > Circle\n");
    CHECK(q.target[rm_button_index(RM_TRIANGLE)] == RM_RTRIGGER && q.then[rm_button_index(RM_TRIANGLE)] == RM_CIRCLE);
    CHECK(rm_count_inputs(RM_RTRIGGER | RM_CIRCLE) == 2);

    RmTable t;
    rm_table_build(&t, &q);
    CHECK(t.count == 1 && t.chords == 1);
    RmChordState st[RM_NUM_BUTTONS] = {{0}};
    unsigned base = 0xFFFF0000u;   /* also exercises clock wraparound */

    /* Held: R immediately, Circle joins after the delay, Triangle itself hidden. */
    CHECK(rm_table_apply_timed(&t, st, RM_TRIANGLE, base, 0) == RM_RTRIGGER);
    CHECK(rm_table_apply_timed(&t, st, RM_TRIANGLE, base + 30000, 0) == RM_RTRIGGER);
    CHECK(rm_table_apply_timed(&t, st, RM_TRIANGLE, base + RM_CHORD_DELAY_US, 0) == (RM_RTRIGGER | RM_CIRCLE));
    CHECK(rm_table_apply_timed(&t, st, RM_TRIANGLE | RM_UP, base + 500000, 0) == (RM_RTRIGGER | RM_CIRCLE | RM_UP));
    /* Released after the chord played: both go up together. */
    CHECK(rm_table_apply_timed(&t, st, 0, base + 600000, 0) == 0);
    CHECK(!st[0].active);

    /* Quick tap: the whole chord still plays, then releases. */
    unsigned t0 = 1000000;
    CHECK(rm_table_apply_timed(&t, st, RM_TRIANGLE, t0, 0) == RM_RTRIGGER);
    CHECK(rm_table_apply_timed(&t, st, 0, t0 + 20000, 0) == RM_RTRIGGER);
    CHECK(rm_table_apply_timed(&t, st, 0, t0 + RM_CHORD_DELAY_US + 1000, 0) == (RM_RTRIGGER | RM_CIRCLE));
    CHECK(rm_table_apply_timed(&t, st, 0, t0 + RM_CHORD_DELAY_US + RM_CHORD_HOLD_US, 0) == 0);

    /* Stateless apply treats a held chord as fully pressed (used for latch edges). */
    CHECK(rm_table_apply(&t, RM_TRIANGLE) == (RM_RTRIGGER | RM_CIRCLE));

    /* Chord into the stick: forced directions follow the steps. */
    p = parse("Cross = StickLeft > Square\n");
    rm_table_build(&t, &p);
    RmChordState st2[RM_NUM_BUTTONS] = {{0}};
    rm_u32 forced;
    CHECK((rm_table_apply_timed(&t, st2, RM_CROSS, 0, &forced) & RM_REAL_BUTTONS) == 0 && forced == RM_STICK_LEFT);
    CHECK((rm_table_apply_timed(&t, st2, RM_CROSS, RM_CHORD_DELAY_US, &forced) & RM_REAL_BUTTONS) == RM_SQUARE);

    /* Per-profile chord delay. */
    CHECK(p.chord_delay == RM_CHORD_DELAY_DEFAULT && RM_CHORD_DELAY_DEFAULT == 66);
    p = parse("Triangle = R > Circle\nChordDelay = 150\n");
    CHECK(p.chord_delay == 150 && !rm_profile_is_default(&p));
    rm_table_build(&t, &p);
    CHECK(t.chord_delay_us == 150000);
    RmChordState st3[RM_NUM_BUTTONS] = {{0}};
    CHECK(rm_table_apply_timed(&t, st3, RM_TRIANGLE, 0, 0) == RM_RTRIGGER);
    CHECK(rm_table_apply_timed(&t, st3, RM_TRIANGLE, 100000, 0) == RM_RTRIGGER);
    CHECK(rm_table_apply_timed(&t, st3, RM_TRIANGLE, 150000, 0) == (RM_RTRIGGER | RM_CIRCLE));
    /* A tap holds the full chord until delay + hold. */
    CHECK(rm_table_apply_timed(&t, st3, 0, 150000 + RM_CHORD_HOLD_US - 1, 0) == (RM_RTRIGGER | RM_CIRCLE));
    CHECK(rm_table_apply_timed(&t, st3, 0, 150000 + RM_CHORD_HOLD_US, 0) == 0);

    CHECK(rm_parse_chord_delay("66", 2) == 66);
    CHECK(rm_parse_chord_delay("120ms", 5) == 120);
    CHECK(rm_parse_chord_delay("90 ms", 5) == 90);
    CHECK(rm_parse_chord_delay("1", 1) == RM_CHORD_DELAY_MIN);
    CHECK(rm_parse_chord_delay("99999", 5) == RM_CHORD_DELAY_MAX);
    CHECK(rm_parse_chord_delay("abc", 3) == -1);
    CHECK(rm_parse_chord_delay("12x", 3) == -1);
    p = parse("ChordDelay = nope\n");
    CHECK(p.chord_delay == RM_CHORD_DELAY_DEFAULT);
}

static void test_dirname(void)
{
    char dir[RM_KEY_MAX];
    rm_key_dirname("PSP/GAME/CAVESTORY", dir, sizeof(dir));
    CHECK(strcmp(dir, "PSP_GAME_CAVESTORY") == 0);
    rm_key_dirname("ULUS10013", dir, sizeof(dir));
    CHECK(strcmp(dir, "ULUS10013") == 0);
}

static void test_gameid(void)
{
    CHECK(rm_is_gameid("ULUS10013"));
    CHECK(rm_is_gameid("slus00594"));
    CHECK(!rm_is_gameid("ULUS-1001"));
    CHECK(!rm_is_gameid("PSP/GAME/"));
}

static RmSettings settings(const char *text)
{
    RmSettings st;
    rm_settings_parse(&st, text, (int)strlen(text));
    return st;
}

static void test_settings(void)
{
    RmSettings st = settings("");
    CHECK(st.switch_button == 0 && st.switch_hold == RM_SWITCH_HOLD_DEFAULT);

    st = settings("# comment\nSwitchButton = Note\nSwitchHold = 0.5\n");
    CHECK(st.switch_button == RM_NOTE && st.switch_hold == 5);
    st = settings("switchbutton = select\nswitchhold = 2s\n");
    CHECK(st.switch_button == RM_SELECT && st.switch_hold == 20);
    st = settings("SwitchButton = Triangle\nSwitchHold = 0\n");
    CHECK(st.switch_button == RM_TRIANGLE && st.switch_hold == 0);

    /* Combos of up to 3 real buttons. */
    CHECK(settings("SwitchButton = L + R\n").switch_button == (RM_LTRIGGER | RM_RTRIGGER));
    CHECK(settings("SwitchButton = Note + R + Select\n").switch_button == (RM_NOTE | RM_RTRIGGER | RM_SELECT));

    /* Too many, the stick, or unknown: off. */
    CHECK(settings("SwitchButton = L + R + Select + Start\n").switch_button == 0);
    CHECK(settings("SwitchButton = StickUp\n").switch_button == 0);
    CHECK(settings("SwitchButton = L + StickUp\n").switch_button == 0);
    CHECK(settings("SwitchButton = Bogus\n").switch_button == 0);
    CHECK(settings("SwitchButton = None\n").switch_button == 0);

    /* Hold: clamped, bad values ignored. */
    CHECK(settings("SwitchHold = 9.9\n").switch_hold == RM_SWITCH_HOLD_MAX);
    CHECK(settings("SwitchHold = abc\n").switch_hold == RM_SWITCH_HOLD_DEFAULT);
    CHECK(rm_parse_hold("1.25", 4) == 12);
    CHECK(rm_parse_hold(".5", 2) == 5);
    CHECK(rm_parse_hold("", 0) == -1);

    char buf[8];
    rm_format_hold(0, buf, sizeof(buf));
    CHECK(strcmp(buf, "0.0") == 0);
    rm_format_hold(15, buf, sizeof(buf));
    CHECK(strcmp(buf, "1.5") == 0);
    rm_format_hold(20, buf, sizeof(buf));
    CHECK(strcmp(buf, "2.0") == 0);
}

static void test_stricmp(void)
{
    CHECK(rm_stricmp("abc", "ABC") == 0);
    CHECK(rm_stricmp("Boss", "attack") > 0);
    CHECK(rm_stricmp("Mapping 1", "mapping 2") < 0);
    CHECK(rm_stricmp("ab", "abc") < 0);
}

int main(void)
{
    test_parse_buttons();
    test_identity();
    test_swap();
    test_system_source();
    test_disable_and_combo();
    test_negative_logic();
    test_titles();
    test_gameid();
    test_dirname();
    test_stick();
    test_chord();
    test_settings();
    test_stricmp();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    printf("All remap tests passed\n");
    return 0;
}
