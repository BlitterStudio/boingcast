/* test_title.c - song titles for the TV: tidying, file names, and the trip
 * from Latin-1 into a JSON string. */
#include "bc_test.h"
#include "../src/core/bc_title.h"

static char out[300];

static const char *clean(const char *s, size_t cap) { bc_title_clean(out, cap, s); return out; }
static const char *path(const char *s) { bc_title_from_path(out, BC_TITLE_MAX, s); return out; }
static const char *json(const char *s, size_t cap) { bc_title_json(out, cap, s); return out; }

static void test_clean(void)
{
    BC_CHECK(!strcmp(clean("  space\tdebris \x01\x9F\n", 64), "space debris"));
    BC_CHECK(!strcmp(clean("", 64), ""));
    BC_CHECK(!strcmp(clean(" \r\n", 64), ""));
    BC_CHECK(!strcmp(clean("abcdef", 4), "abc"));
    BC_CHECK(!strcmp(clean("ab cd", 4), "ab"));         /* no blank left at the cut */
    BC_CHECK(!strcmp(clean("x", 1), ""));
    BC_CHECK(!strcmp(clean("\xC4pfel", 64), "\xC4pfel"));
}

static void test_path(void)
{
    char longname[400];
    BC_CHECK(!strcmp(path("Music:Mods/Space Debris.wav"), "Space Debris"));
    BC_CHECK(!strcmp(path("Work:song.WAV"), "song"));
    BC_CHECK(!strcmp(path("song"), "song"));
    BC_CHECK(!strcmp(path("/tmp/a.b/song.wav"), "song"));
    BC_CHECK(!strcmp(path("/tmp/a.b/song"), "song"));
    BC_CHECK(!strcmp(path("Vol. 2 Intro"), "Vol. 2 Intro"));
    BC_CHECK(!strcmp(path("mod.elysium"), "mod.elysium"));      /* too long for an extension */
    BC_CHECK(!strcmp(path(".wav"), ".wav"));
    BC_CHECK(!strcmp(path("a.b.wav"), "a.b"));
    BC_CHECK(!strcmp(path("dots."), "dots."));
    BC_CHECK(!strcmp(path("RAM:"), ""));
    memset(longname, 'x', sizeof longname - 1);
    longname[sizeof longname - 1] = 0;
    BC_CHECK(strlen(path(longname)) == BC_TITLE_MAX - 1);
}

static void test_json(void)
{
    char worst[BC_TITLE_MAX];
    BC_CHECK(!strcmp(json("plain", 64), "plain"));
    BC_CHECK(!strcmp(json("a\"b\\c", 64), "a\\\"b\\\\c"));
    BC_CHECK(!strcmp(json("a\nb\x1F\x7F\x85", 64), "a\\u000ab\\u001f\\u007f\\u0085"));
    BC_CHECK(!strcmp(json("Gr\xFC\xDF" "e", 64), "Gr\xC3\xBC\xC3\x9F" "e"));
    BC_CHECK(!strcmp(json("\xA0\xBF\xC0\xFF", 64), "\xC2\xA0\xC2\xBF\xC3\x80\xC3\xBF"));
    BC_CHECK(!strcmp(json("", 64), ""));
    /* cut at whole characters and whole escapes */
    BC_CHECK(!strcmp(json("ab\"", 4), "ab"));
    BC_CHECK(!strcmp(json("ab\"", 5), "ab\\\""));
    BC_CHECK(!strcmp(json("ab\xFC", 4), "ab"));
    BC_CHECK(!strcmp(json("\n", 6), ""));
    BC_CHECK(!strcmp(json("\n", 7), "\\u000a"));
    BC_CHECK(!strcmp(json("x", 1), ""));
    /* the longest clean title fits whole */
    memset(worst, '"', sizeof worst - 1);
    worst[sizeof worst - 1] = 0;
    BC_CHECK(strlen(json(worst, BC_TITLE_JSON_MAX)) == 2 * (BC_TITLE_MAX - 1));
}

int main(void)
{
    test_clean();
    test_path();
    test_json();
    return bc_test_done();
}
