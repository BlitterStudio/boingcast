/* bc_title.h - a song title on its way to the TV: from a file name or from
 * a player, tidied up, then written as JSON text. The Amiga speaks Latin-1,
 * JSON speaks UTF-8. */
#ifndef BC_TITLE_H
#define BC_TITLE_H

#include "bc_types.h"

#define BC_TITLE_MAX 128                    /* Latin-1 characters with the NUL */
#define BC_TITLE_JSON_MAX (2 * BC_TITLE_MAX)    /* a clean title as JSON always fits */

/* A bounded copy: control characters become blanks, runs of blanks one
 * blank, none at the ends. */
void bc_title_clean(char *out, size_t cap, const char *s);
/* The file name without its path (after the last '/' or ':') and without an
 * extension of one to four letters or digits. */
void bc_title_from_path(char *out, size_t cap, const char *path);
/* Latin-1 to the inside of a JSON string: UTF-8, quote and backslash
 * escaped, control characters as \u00XX. Cut at a whole character. */
void bc_title_json(char *out, size_t cap, const char *s);

#endif
