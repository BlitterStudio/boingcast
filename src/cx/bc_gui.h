/* bc_gui.h - BoingCast's Workbench frontend (GadTools only, OS 3.0+):
 * title-bar button, receiver popup, PIN / pairing / address requesters,
 * error requesters, Tools menu item and the About window. The GUI only
 * reports what the user did (bc_gui_action); bc_cx.c carries it out. */
#ifndef BC_GUI_H
#define BC_GUI_H

#include <exec/types.h>
#include "../engine/bc_engine.h"

typedef enum bc_gui_act {
    BC_ACT_NONE, BC_ACT_CONNECT, BC_ACT_STOP, BC_ACT_SEARCH, BC_ACT_VOLUME,
    BC_ACT_PIN, BC_ACT_CANCEL_PAIRING, BC_ACT_ADD_RECEIVER, BC_ACT_MIRROR, BC_ACT_PLAY, BC_ACT_QUIT
} bc_gui_act;

typedef struct bc_gui_action {
    bc_gui_act act;
    int index;                  /* CONNECT: entry of the list */
    int value;                  /* VOLUME */
    char text[64];              /* PIN code; ADD_RECEIVER: name */
    char addr[64];              /* ADD_RECEIVER */
    int port, kind;             /* ADD_RECEIVER: kind 0 ATV, 1 HomePod/Mac, 2 AP1, 3 AP1 pw */
    char path[256];             /* PLAY: a file dropped on the AppIcon */
} bc_gui_action;

typedef struct bc_gui bc_gui;

/* Strings from the catalog (English built in). */
void bc_locale_open(void);
void bc_locale_close(void);
const char *bc_str(int id);

bc_gui *bc_gui_open(bc_bool button);
void bc_gui_close(bc_gui *g);
/* Signals to wait for. */
ULONG bc_gui_signals(bc_gui *g);
/* Handle what arrived; returns 1 and fills a with one action, 0 if none. */
int bc_gui_handle(bc_gui *g, bc_gui_action *a);

/* State shown by the button, the popup and the About window. */
typedef struct bc_gui_info {
    bc_engine_state state;
    const char *receiver;       /* connected receiver, or NULL */
    const char *error;          /* last error text, or NULL */
    int volume;
    const bc_mdns_receiver *list;
    int count, active;          /* active: index of the connected one, -1 */
    const char *how;            /* how the last search worked */
    const char *hotkey;
    unsigned long packets, retransmits, underruns;
    unsigned long not_sent;     /* refused by the network stack */
    const char *kernels;        /* "chacha=C poly=C mont=C" */
    int mirror;                 /* -1: no LOCALUNIT set, 0 off, 1 on */
    const char *mirror_mode;    /* "in sync" / "direct" */
    const char *playing;        /* "playing file m:ss / m:ss to X", or NULL */
} bc_gui_info;
void bc_gui_update(bc_gui *g, const bc_gui_info *info);

void bc_gui_about(bc_gui *g, int page);    /* page 0..3, -1: keep */
void bc_gui_popup(bc_gui *g);              /* open (or bring to front) */
/* An icon on the Workbench (tooltype APPICON=YES): a double-click opens the
 * popup, a sound file dropped on it plays (BC_ACT_PLAY). */
void bc_gui_appicon(bc_gui *g, bc_bool on);
void bc_gui_ask_pin(bc_gui *g, const char *receiver);
void bc_gui_pairing(bc_gui *g, const char *receiver, int percent);   /* percent < 0 closes */
void bc_gui_error(bc_gui *g, int msg_id, const char *detail);
void bc_gui_close_windows(bc_gui *g);
void bc_gui_address(bc_gui *g);            /* the Add receiver window */      /* all but the button (look tests) */

#endif
