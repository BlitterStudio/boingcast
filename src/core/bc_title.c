/* bc_title.c - song titles for the TV. See bc_title.h. */
#include <string.h>
#include "bc_title.h"

/* C0 and C1 controls and DEL: nothing to see here */
static bc_bool is_control(unsigned char c) { return c < 32 || (c >= 127 && c < 160); }

void bc_title_clean(char *out, size_t cap, const char *s)
{
    size_t n = 0;
    bc_bool gap = BC_FALSE;
    if (!cap) return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == ' ' || is_control(c)) { gap = n > 0; continue; }
        if (n + (gap ? 2 : 1) >= cap) break;
        if (gap) out[n++] = ' ';
        gap = BC_FALSE;
        out[n++] = (char)c;
    }
    out[n] = 0;
}

void bc_title_from_path(char *out, size_t cap, const char *path)
{
    const char *b = path, *p, *dot = NULL;
    char name[256];
    size_t n, e = 0;
    for (p = path; *p; p++) if (*p == '/' || *p == ':') b = p + 1;
    for (p = b; *p; p++) if (*p == '.') dot = p;
    n = strlen(b);
    if (dot && dot > b) {               /* ".wav" goes, "Vol. 2 Intro" stays */
        for (p = dot + 1; *p; p++, e++)
            if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) break;
        if (!*p && e >= 1 && e <= 4) n = (size_t)(dot - b);
    }
    if (n >= sizeof name) n = sizeof name - 1;
    memcpy(name, b, n);
    name[n] = 0;
    bc_title_clean(out, cap, name);
}

void bc_title_json(char *out, size_t cap, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    size_t o = 0;
    if (!cap) return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        char t[6];
        size_t n = 0;
        if (is_control(c)) {
            memcpy(t, "\\u00", 4);
            t[4] = hex[c >> 4];
            t[5] = hex[c & 15];
            n = 6;
        } else if (c >= 128) {
            t[n++] = (char)(0xC0 | (c >> 6));
            t[n++] = (char)(0x80 | (c & 0x3F));
        } else {
            if (c == '"' || c == '\\') t[n++] = '\\';
            t[n++] = (char)c;
        }
        if (o + n >= cap) break;
        memcpy(out + o, t, n);
        o += n;
    }
    out[o] = 0;
}
