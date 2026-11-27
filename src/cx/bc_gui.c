/* bc_gui.c - BoingCast frontend (see bc_gui.h). GadTools, the screen's font
 * and DrawInfo pens only: themes, VisualPrefs and 3.2 settings draw the
 * frames and gadgets as they draw everything else. */
#include <exec/types.h>
#include <exec/memory.h>
#include <exec/execbase.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/gadgetclass.h>
#include <intuition/sghooks.h>
#include <devices/inputevent.h>
#include <utility/hooks.h>
#include <graphics/gfxmacros.h>
#include <libraries/gadtools.h>
#include <libraries/locale.h>
#include <workbench/workbench.h>
#include <workbench/icon.h>
#include <workbench/startup.h>
#include <dos/dos.h>
#include <devices/clipboard.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/locale.h>
#include <proto/wb.h>
#include <proto/icon.h>
#include <proto/dos.h>
#include <clib/alib_protos.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "bc_gui.h"
#include "bc_glyph.h"
#include "../bc_version.h"
#define BC_STRINGS_DEFAULTS
#include "bc_strings.h"

extern struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
struct Library *GadToolsBase;
struct LocaleBase *LocaleBase;
struct Library *WorkbenchBase;
extern struct Library *IconBase;     /* opened by bc_cx.c for the tooltypes */

/* ------------------------------------------------------------ locale */

static struct Catalog *g_catalog;

void bc_locale_open(void)
{
    LocaleBase = (struct LocaleBase *)OpenLibrary((STRPTR)"locale.library", 38);
    if (LocaleBase)
        g_catalog = OpenCatalog(NULL, (STRPTR)"BoingCast.catalog",
                                OC_BuiltInLanguage, (ULONG)"english", TAG_DONE);
}

void bc_locale_close(void)
{
    if (LocaleBase) {
        if (g_catalog) CloseCatalog(g_catalog);
        CloseLibrary((struct Library *)LocaleBase);
    }
    g_catalog = NULL;
    LocaleBase = NULL;
}

const char *bc_str(int id)
{
    const char *def = (id >= 0 && id < BC_MSG_COUNT) ? bc_default_strings[id] : "";
    if (g_catalog)
        return (const char *)GetCatalogStr(g_catalog, id, (STRPTR)def);
    return def;
}

/* ------------------------------------------------------------ state */

enum { G_LIST = 1, G_VOLUME, G_MIRROR, G_STOP, G_SEARCH, G_ADDRESS, G_ABOUT, G_STATUS,
       G_PIN, G_PAIR, G_CANCEL, G_A_NAME, G_A_ADDR, G_A_PORT, G_A_KIND, G_A_SAVE,
       G_A_CANCEL, G_P_CANCEL, G_B_PAGE, G_B_TEXT, G_B_COPY, G_B_CLOSE };

typedef struct win {
    struct Window *w;
    struct Gadget *glist;
} win;

#define MAX_ITEMS 24
#define ABOUT_LINES 40

struct bc_gui {
    struct Screen *scr;
    struct DrawInfo *dri;
    APTR vi;
    struct TextAttr *ta;
    UWORD fh;                       /* font height */
    LONG pen_orange, pen_blue, pen_dim, pen_red;
    bc_bool want_button;
    struct Window *button;
    WORD bx, bw, bh;
    struct BitMap *bar_bg;          /* the title bar under the button */
    win popup, pin, pairing, addr, about;
    struct Gadget *g_list, *g_volume, *g_mirror, *g_status, *g_pin, *g_a_name, *g_a_addr,
                  *g_a_port, *g_a_kind, *g_p_text, *g_b_text, *g_b_page;
    struct List items;
    struct Node nodes[MAX_ITEMS];
    char labels[MAX_ITEMS][96];
    struct List lines;
    struct Node line_nodes[ABOUT_LINES];
    char line_text[ABOUT_LINES][80];
    int about_page;
    struct MsgPort *appport;
    struct Window *err_w;          /* open error requester (not modal) */
    struct AppMenuItem *menu;
    struct AppIcon *appicon;
    struct DiskObject *icon;
    bc_gui_info info;
    char status[120], pin_for[64], pair_text[120], pin_hint[2][100];
    WORD pin_hw, pin_hh;
    int pair_pct;
    bc_gui_action pending;
    bc_bool have_pending;
};

/* ------------------------------------------------------------ helpers */

static WORD tlen(bc_gui *g, const char *s)
{
    struct RastPort rp;
    struct TextFont *f;
    WORD w;
    InitRastPort(&rp);
    f = OpenFont(g->ta);
    if (!f) return (WORD)(strlen(s) * 8);
    SetFont(&rp, f);
    w = (WORD)TextLength(&rp, (STRPTR)s, (UWORD)strlen(s));
    CloseFont(f);
    return w;
}

static void close_win(win *x)
{
    if (x->w) {
        struct IntuiMessage *m;
        while ((m = GT_GetIMsg(x->w->UserPort)) != NULL) GT_ReplyIMsg(m);
        CloseWindow(x->w);
        x->w = NULL;
    }
    if (x->glist) {
        FreeGadgets(x->glist);
        x->glist = NULL;
    }
}

static struct Window *open_win(bc_gui *g, win *x, WORD left, WORD top, WORD iw, WORD ih,
                               const char *title, ULONG idcmp)
{
    x->w = OpenWindowTags(NULL,
        WA_PubScreen, (ULONG)g->scr,
        WA_Left, left, WA_Top, top,
        WA_InnerWidth, iw, WA_InnerHeight, ih,
        WA_Title, (ULONG)title,
        WA_Gadgets, (ULONG)x->glist,
        WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
        WA_Activate, TRUE, WA_RMBTrap, TRUE,
        WA_IDCMP, idcmp | IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_VANILLAKEY,
        TAG_DONE);
    if (x->w)
        GT_RefreshWindow(x->w, NULL);
    return x->w;
}

static void ng_init(bc_gui *g, struct NewGadget *ng, WORD l, WORD t, WORD w, WORD h,
                    const char *text, UWORD id, ULONG flags)
{
    memset(ng, 0, sizeof *ng);
    ng->ng_LeftEdge = (WORD)(g->scr->WBorLeft + l);
    ng->ng_TopEdge = (WORD)(g->scr->WBorTop + g->fh + 1 + t);
    ng->ng_Width = w;
    ng->ng_Height = h;
    ng->ng_GadgetText = (STRPTR)text;
    ng->ng_TextAttr = g->ta;
    ng->ng_GadgetID = id;
    ng->ng_Flags = flags;
    ng->ng_VisualInfo = g->vi;
}

/* ------------------------------------------------------------ button */

/* The speaker is drawn from its geometry at the bar's height (bc_glyph.c),
 * over a copy of the title bar taken before the button opened, so themed
 * and gradient bars show through. Body in the bar's text pen, lit waves in
 * the state colour, the others dim. */
typedef struct glyph_ctx { struct RastPort *rp; LONG pen[4]; } glyph_ctx;

static void glyph_fill(void *c, int x0, int y0, int x1, int y1, int ink)
{
    glyph_ctx *k = (glyph_ctx *)c;
    SetAPen(k->rp, (ULONG)k->pen[ink]);
    RectFill(k->rp, (WORD)x0, (WORD)y0, (WORD)x1, (WORD)y1);
}

/* A pen that shows on a background: ObtainBestPen gives the nearest colour,
 * which on a 4- or 8-colour screen can be the background itself. */
static UWORD ink(LONG pen, UWORD bg, UWORD fallback)
{
    return (UWORD)(pen >= 0 && (UWORD)pen != bg ? pen : fallback);
}

static void draw_button(bc_gui *g, bc_bool pressed)
{
    struct RastPort *rp;
    UWORD *pens;
    glyph_ctx k;
    int waves, gh, gw;
    if (!g->button) return;
    rp = g->button->RPort;
    pens = g->dri->dri_Pens;
    if (g->bar_bg)
        BltBitMapRastPort(g->bar_bg, 0, 0, rp, 0, 0, g->bw, g->bh, 0xC0);
    else {
        SetAPen(rp, pens[BARBLOCKPEN]);
        RectFill(rp, 0, 0, (WORD)(g->bw - 1), (WORD)(g->bh - 1));
    }
    if (pressed)
        DrawBevelBox(rp, 0, 0, g->bw, g->bh, GT_VisualInfo, (ULONG)g->vi, GTBB_Recessed, TRUE, TAG_DONE);
    k.rp = rp;
    k.pen[BC_INK_BODY] = pens[BARDETAILPEN];
    k.pen[BC_INK_DIM] = ink(g->pen_dim, pens[BARBLOCKPEN], pens[BARBLOCKPEN]);   /* may vanish: fine */
    k.pen[BC_INK_CROSS] = ink(g->pen_red, pens[BARBLOCKPEN], pens[BARDETAILPEN]);
    switch (g->info.state) {
    case BC_ENG_STREAMING:
        k.pen[BC_INK_WAVE] = ink(g->pen_blue, pens[BARBLOCKPEN], ink(pens[FILLPEN], pens[BARBLOCKPEN], pens[BARDETAILPEN]));
        waves = 3; break;
    case BC_ENG_CONNECTING: case BC_ENG_PAIRING: case BC_ENG_WAIT_PIN:
        k.pen[BC_INK_WAVE] = ink(g->pen_orange, pens[BARBLOCKPEN], pens[BARDETAILPEN]); waves = 2; break;
    case BC_ENG_FAILED:
        k.pen[BC_INK_WAVE] = k.pen[BC_INK_CROSS]; waves = -1; break;
    default:
        k.pen[BC_INK_WAVE] = pens[BARDETAILPEN]; waves = 1; break;
    }
    gh = g->bh - 2;
    gw = bc_glyph_width(gh);
    bc_glyph_speaker((g->bw - gw) / 2, 1, gh, waves, glyph_fill, &k);
}

static void open_button(bc_gui *g)
{
    struct Gadget *sg;
    WORD depth_left = g->scr->Width;
    for (sg = g->scr->FirstGadget; sg; sg = sg->NextGadget)
        if ((sg->GadgetType & GTYP_SYSTYPEMASK) == GTYP_SDEPTH)
            depth_left = (WORD)((sg->Flags & GFLG_RELRIGHT) ? g->scr->Width + sg->LeftEdge : sg->LeftEdge);
    g->bh = (WORD)(g->scr->BarHeight + 1);
    g->bw = (WORD)(bc_glyph_width(g->bh - 2) + 6);
    g->bx = (WORD)(depth_left - g->bw);
    /* keep what the bar looks like there (theme, gradient, pattern) */
    g->bar_bg = AllocBitMap((ULONG)g->bw, (ULONG)g->bh, (ULONG)GetBitMapAttr(g->scr->RastPort.BitMap, BMA_DEPTH),
                            0, g->scr->RastPort.BitMap);
    if (g->bar_bg)
        BltBitMap(g->scr->RastPort.BitMap, g->bx, 0, g->bar_bg, 0, 0, g->bw, g->bh, 0xC0, 0xFF, NULL);
    g->button = OpenWindowTags(NULL,
        WA_PubScreen, (ULONG)g->scr,
        WA_Left, g->bx, WA_Top, 0, WA_Width, g->bw, WA_Height, g->bh,
        WA_Borderless, TRUE, WA_Activate, FALSE, WA_RMBTrap, TRUE,
        WA_SimpleRefresh, TRUE, WA_NoCareRefresh, TRUE,
        WA_IDCMP, IDCMP_MOUSEBUTTONS,
        TAG_DONE);
    draw_button(g, BC_FALSE);
}

/* ------------------------------------------------------------ popup */

static const char *kind_text(const bc_mdns_receiver *r)
{
    switch (r->auth) {
    case BC_AUTH_PIN: return bc_str(MSG_KIND_AP2_CODE);
    case BC_AUTH_TRANSIENT: return bc_str(MSG_KIND_AP2);
    case BC_AUTH_PASSWORD: return bc_str(MSG_KIND_PASSWORD);
    case BC_AUTH_LEGACY: return bc_str(MSG_KIND_UNSUPPORTED);
    default: return bc_str(MSG_KIND_AP1);
    }
}

static void build_items(bc_gui *g)
{
    int i, n = g->info.count < MAX_ITEMS ? g->info.count : MAX_ITEMS;
    NewList(&g->items);
    for (i = 0; i < n; i++) {
        sprintf(g->labels[i], "%s %.40s  (%.20s)", i == g->info.active ? "*" : " ",
                g->info.list[i].name, kind_text(&g->info.list[i]));
        g->nodes[i].ln_Name = g->labels[i];
        AddTail(&g->items, &g->nodes[i]);
    }
    if (!n) {                           /* offer the way out (how it searched: About, page 3) */
        strcpy(g->labels[0], bc_str(MSG_NO_RECEIVERS));
        sprintf(g->labels[1], "  -> %.80s", bc_str(MSG_ADDRESS));
        g->nodes[0].ln_Name = g->labels[0];
        g->nodes[1].ln_Name = g->labels[1];
        AddTail(&g->items, &g->nodes[0]);
        AddTail(&g->items, &g->nodes[1]);
    }
}

static void status_text(bc_gui *g)
{
    const char *who = g->info.receiver ? g->info.receiver : "";
    switch (g->info.state) {
    case BC_ENG_CONNECTING: sprintf(g->status, bc_str(MSG_STATE_CONNECTING), who); break;
    case BC_ENG_PAIRING: case BC_ENG_WAIT_PIN: sprintf(g->status, bc_str(MSG_STATE_PAIRING), who); break;
    case BC_ENG_STREAMING:
        if (g->info.playing) { strncpy(g->status, g->info.playing, sizeof g->status - 1); g->status[sizeof g->status - 1] = 0; }
        else sprintf(g->status, bc_str(MSG_STATE_STREAMING), who);
        break;
    case BC_ENG_FAILED: sprintf(g->status, bc_str(MSG_STATE_FAILED), g->info.error ? g->info.error : ""); break;
    default: strcpy(g->status, bc_str(MSG_STATE_IDLE)); break;
    }
}

void bc_gui_popup(bc_gui *g)
{
    struct NewGadget ng;
    struct Gadget *gad;
    WORD w, bw, lh, top, x;
    const char *b[4];
    int i;
    if (g->popup.w) { WindowToFront(g->popup.w); ActivateWindow(g->popup.w); return; }
    if (g->info.count == 0) {           /* nothing known yet: search when it opens */
        memset(&g->pending, 0, sizeof g->pending);
        g->pending.act = BC_ACT_SEARCH;
        g->have_pending = BC_TRUE;
    }
    b[0] = bc_str(MSG_STOP); b[1] = bc_str(MSG_SEARCH); b[2] = bc_str(MSG_ADDRESS); b[3] = bc_str(MSG_ABOUT);
    bw = 0;
    for (i = 0; i < 4; i++) { WORD t = tlen(g, b[i]); if (t > bw) bw = t; }
    bw = (WORD)(bw + 16);
    w = (WORD)(4 * bw + 3 * 4);
    if (w < 32 * 8) w = 32 * 8;
    lh = (WORD)(g->fh * 6 + 4);
    build_items(g);
    status_text(g);
    {   /* wide enough for the longest receiver (Macs have long names), at most half the screen */
        struct Node *n;
        for (n = g->items.lh_Head; n->ln_Succ; n = n->ln_Succ) {
            WORD t = (WORD)(tlen(g, n->ln_Name) + 28);
            if (t > w) w = t;
        }
        if (tlen(g, g->status) + 8 > w) w = (WORD)(tlen(g, g->status) + 8);
        if (w > g->scr->Width / 2) w = (WORD)(g->scr->Width / 2);
        if (w < 4 * bw + 3 * 4) w = (WORD)(4 * bw + 3 * 4);     /* the button row always fits */
    }
    gad = CreateContext(&g->popup.glist);
    ng_init(g, &ng, 4, 4, w, lh, NULL, G_LIST, 0);
    g->g_list = gad = CreateGadget(LISTVIEW_KIND, gad, &ng, GTLV_Labels, (ULONG)&g->items,
                                   GTLV_ShowSelected, 0, TAG_DONE);
    top = (WORD)(4 + lh + 4);
    x = (WORD)(tlen(g, bc_str(MSG_VOLUME)) + 12);
    ng_init(g, &ng, x, top, (WORD)(w - x - 40), (WORD)(g->fh + 2), bc_str(MSG_VOLUME), G_VOLUME, PLACETEXT_LEFT);
    g->g_volume = gad = CreateGadget(SLIDER_KIND, gad, &ng, GTSL_Min, 0, GTSL_Max, 100,
                                     GTSL_Level, g->info.volume, GTSL_LevelFormat, (ULONG)"%3ld",
                                     GTSL_MaxLevelLen, 3, GTSL_LevelPlace, PLACETEXT_RIGHT,
                                     GA_RelVerify, TRUE, TAG_DONE);
    top = (WORD)(top + g->fh + 8);
    if (g->info.mirror >= 0) {          /* only when a local AHI unit is set */
        static char label[48];
        sprintf(label, "%s (%s)", bc_str(MSG_ALSO_HERE), g->info.mirror_mode ? g->info.mirror_mode : "");
        ng_init(g, &ng, 4, top, 26, (WORD)(g->fh + 3), label, G_MIRROR, PLACETEXT_RIGHT);
        g->g_mirror = gad = CreateGadget(CHECKBOX_KIND, gad, &ng, GTCB_Checked, g->info.mirror == 1,
                                         GTCB_Scaled, TRUE, TAG_DONE);
        top = (WORD)(top + g->fh + 8);
    } else {
        g->g_mirror = NULL;
    }
    for (i = 0; i < 4; i++) {
        ng_init(g, &ng, (WORD)(4 + i * (bw + 4)), top, bw, (WORD)(g->fh + 6), b[i], (UWORD)(G_STOP + i), PLACETEXT_IN);
        gad = CreateGadget(BUTTON_KIND, gad, &ng, GA_Disabled, i == 0 && g->info.state == BC_ENG_IDLE, TAG_DONE);
    }
    top = (WORD)(top + g->fh + 10);
    ng_init(g, &ng, 4, top, w, (WORD)(g->fh + 2), NULL, G_STATUS, 0);
    g->g_status = gad = CreateGadget(TEXT_KIND, gad, &ng, GTTX_Text, (ULONG)g->status, TAG_DONE);
    if (!gad) { close_win(&g->popup); return; }
    open_win(g, &g->popup, (WORD)(g->bx + g->bw - w - 8 > 0 ? g->bx + g->bw - w - 8 : 0),
             (WORD)(g->scr->BarHeight + 1), (WORD)(w + 8), (WORD)(top + g->fh + 6),
             bc_str(MSG_POPUP_TITLE), LISTVIEWIDCMP | SLIDERIDCMP | BUTTONIDCMP | CHECKBOXIDCMP | IDCMP_INACTIVEWINDOW);
    draw_button(g, BC_TRUE);
}

static void refresh_popup(bc_gui *g)
{
    struct Node *n;
    WORD need = 0;
    if (!g->popup.w) return;
    GT_SetGadgetAttrs(g->g_list, g->popup.w, NULL, GTLV_Labels, ~0UL, TAG_DONE);
    build_items(g);
    /* a longer name arrived after the popup opened: open it again, wider */
    for (n = g->items.lh_Head; n->ln_Succ; n = n->ln_Succ) {
        WORD t = (WORD)(tlen(g, n->ln_Name) + 28);
        if (t > need) need = t;
    }
    if (need > g->g_list->Width + 4 && g->g_list->Width < g->scr->Width / 2) {
        close_win(&g->popup);
        bc_gui_popup(g);
        return;
    }
    GT_SetGadgetAttrs(g->g_list, g->popup.w, NULL, GTLV_Labels, (ULONG)&g->items, TAG_DONE);
    status_text(g);
    GT_SetGadgetAttrs(g->g_status, g->popup.w, NULL, GTTX_Text, (ULONG)g->status, TAG_DONE);
    GT_SetGadgetAttrs(g->g_volume, g->popup.w, NULL, GTSL_Level, g->info.volume, TAG_DONE);
}

/* ------------------------------------------------------------ requesters */

/* The code requester: a framed head with the speaker, the receiver's name in
 * bold and the hint; a field four digits wide in the middle, which pairs by
 * itself once four digits are in; Pair and Cancel of equal width. Every size
 * comes from the screen font. */
static void draw_pin_head(bc_gui *g)
{
    struct RastPort *rp;
    struct TextFont *f;
    glyph_ctx k;
    WORD l, t, gx, tx;
    UWORD *pens = g->dri->dri_Pens;
    int gh = 2 * g->fh;
    if (!g->pin.w) return;
    rp = g->pin.w->RPort;
    l = (WORD)(g->pin.w->BorderLeft + 4);
    t = (WORD)(g->pin.w->BorderTop + 4);
    DrawBevelBox(rp, l, t, g->pin_hw, g->pin_hh, GT_VisualInfo, (ULONG)g->vi, GTBB_Recessed, TRUE, TAG_DONE);
    k.rp = rp;
    k.pen[BC_INK_BODY] = pens[TEXTPEN];
    k.pen[BC_INK_WAVE] = ink(g->pen_orange, pens[BACKGROUNDPEN], ink(pens[FILLPEN], pens[BACKGROUNDPEN], pens[TEXTPEN]));
    k.pen[BC_INK_DIM] = ink(g->pen_dim, pens[BACKGROUNDPEN], pens[SHINEPEN]);
    k.pen[BC_INK_CROSS] = k.pen[BC_INK_WAVE];
    gx = (WORD)(l + 8);
    bc_glyph_speaker(gx, t + (g->pin_hh - gh) / 2, gh, 2, glyph_fill, &k);
    tx = (WORD)(gx + bc_glyph_width(gh) + 8);
    f = OpenFont(g->ta);
    if (f) SetFont(rp, f);
    SetAPen(rp, pens[TEXTPEN]);
    SetDrMd(rp, JAM1);
    SetSoftStyle(rp, FSF_BOLD, AskSoftStyle(rp));
    Move(rp, tx, (WORD)(t + 6 + rp->TxBaseline));
    Text(rp, (STRPTR)g->pin_for, (UWORD)strlen(g->pin_for));
    SetSoftStyle(rp, FS_NORMAL, AskSoftStyle(rp));
    Move(rp, tx, (WORD)(t + 6 + g->fh + 3 + rp->TxBaseline));
    Text(rp, (STRPTR)g->pin_hint[0], (UWORD)strlen(g->pin_hint[0]));
    Move(rp, tx, (WORD)(t + 6 + 2 * (g->fh + 3) + rp->TxBaseline));
    Text(rp, (STRPTR)g->pin_hint[1], (UWORD)strlen(g->pin_hint[1]));
    SetAPen(rp, pens[SHADOWPEN] != pens[BACKGROUNDPEN] ? pens[SHADOWPEN] : pens[TEXTPEN]);
    Move(rp, tx, (WORD)(t + 6 + 3 * (g->fh + 3) + rp->TxBaseline));
    Text(rp, (STRPTR)bc_str(MSG_PIN_SOON), (UWORD)strlen(bc_str(MSG_PIN_SOON)));
    if (f) CloseFont(f);
}


/* Esc in the code field ends the field with code 27, so it cancels at once
 * (by default Intuition only leaves the field and a second Esc is needed). */
static struct Hook pin_edit_hook;

static ULONG pin_edit(__reg("a0") struct Hook *h, __reg("a2") struct SGWork *sgw, __reg("a1") ULONG *msg)
{
    (void)h;
    if (*msg != SGH_KEY) return 0;
    if (sgw->IEvent && sgw->IEvent->ie_Code == 0x45) {       /* raw key Esc */
        sgw->Actions = (sgw->Actions & ~SGA_USE) | SGA_END;
        sgw->Code = 27;
    }
    return ~0UL;
}

void bc_gui_ask_pin(bc_gui *g, const char *receiver)
{
    struct NewGadget ng;
    struct Gadget *gad;
    char text[160], *nl, *q;
    WORD w, top, tw, fw, bw, gw;
    int gh = 2 * g->fh;
    close_win(&g->pin);
    strncpy(g->pin_for, receiver ? receiver : "", sizeof g->pin_for - 1);
    /* the hint without the name: the catalog text is '"%s" shows ...\n...' */
    sprintf(text, bc_str(MSG_PIN_TEXT), g->pin_for);
    q = strstr(text, g->pin_for);
    if (q && g->pin_for[0]) {
        q += strlen(g->pin_for);
        if (*q == '"') q++;
        while (*q == ' ') q++;
    } else q = text;
    nl = strchr(q, '\n');
    if (nl) *nl = 0;
    strncpy(g->pin_hint[0], q, sizeof g->pin_hint[0] - 1);
    strncpy(g->pin_hint[1], nl ? nl + 1 : "", sizeof g->pin_hint[1] - 1);
    /* sizes */
    gw = (WORD)bc_glyph_width(gh);
    tw = tlen(g, g->pin_for);
    if (tlen(g, g->pin_hint[0]) > tw) tw = tlen(g, g->pin_hint[0]);
    if (tlen(g, g->pin_hint[1]) > tw) tw = tlen(g, g->pin_hint[1]);
    if (tlen(g, bc_str(MSG_PIN_SOON)) > tw) tw = tlen(g, bc_str(MSG_PIN_SOON));
    w = (WORD)(8 + gw + 8 + tw + 12);
    bw = tlen(g, bc_str(MSG_PAIR));
    if (tlen(g, bc_str(MSG_CANCEL)) > bw) bw = tlen(g, bc_str(MSG_CANCEL));
    bw = (WORD)(bw + 32);
    if (w < 2 * bw + 40) w = (WORD)(2 * bw + 40);
    if (w < 240) w = 240;
    g->pin_hw = w;
    g->pin_hh = (WORD)(12 + 4 * g->fh + 9);
    if (g->pin_hh < gh + 8) g->pin_hh = (WORD)(gh + 8);
    gad = CreateContext(&g->pin.glist);
    top = (WORD)(g->pin_hh + 12);
    fw = (WORD)(tlen(g, "0000") + 24);
    ng_init(g, &ng, (WORD)((w - fw) / 2 + 4), top, fw, (WORD)(g->fh + 6), bc_str(MSG_PIN_LABEL), G_PIN, PLACETEXT_LEFT);
    ng.ng_TopEdge = (WORD)(g->scr->WBorTop + g->fh + 1 + top);
    pin_edit_hook.h_Entry = (HOOKFUNC)pin_edit;
    g->g_pin = gad = CreateGadget(STRING_KIND, gad, &ng, GTST_MaxChars, 4, GTST_EditHook, (ULONG)&pin_edit_hook,
                                  STRINGA_Justification, GACT_STRINGCENTER, TAG_DONE);
    top = (WORD)(top + g->fh + 16);
    ng_init(g, &ng, 4, top, bw, (WORD)(g->fh + 6), bc_str(MSG_PAIR), G_PAIR, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    ng_init(g, &ng, (WORD)(w + 4 - bw), top, bw, (WORD)(g->fh + 6), bc_str(MSG_CANCEL), G_CANCEL, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    if (!gad) { close_win(&g->pin); return; }
    if (open_win(g, &g->pin, (WORD)((g->scr->Width - w) / 2), (WORD)(g->scr->Height / 3), (WORD)(w + 8),
                 (WORD)(top + g->fh + 10), bc_str(MSG_POPUP_TITLE), STRINGIDCMP | BUTTONIDCMP | IDCMP_INTUITICKS)) {
        draw_pin_head(g);
        ActivateGadget(g->g_pin, g->pin.w, NULL);
    }
}

/* Four digits typed: the code is complete. */
static bc_bool pin_complete(bc_gui *g)
{
    const char *b;
    int i;
    if (!g->g_pin) return BC_FALSE;
    b = (const char *)((struct StringInfo *)g->g_pin->SpecialInfo)->Buffer;
    for (i = 0; i < 4; i++)
        if (b[i] < '0' || b[i] > '9') return BC_FALSE;
    return b[4] == 0;
}

static void draw_bar(bc_gui *g)
{
    struct RastPort *rp;
    WORD l, t, w, h;
    if (!g->pairing.w) return;
    rp = g->pairing.w->RPort;
    l = (WORD)(g->pairing.w->BorderLeft + 4);
    t = (WORD)(g->pairing.w->BorderTop + 8 + g->fh);
    w = (WORD)(g->pairing.w->Width - g->pairing.w->BorderLeft - g->pairing.w->BorderRight - 8);
    h = (WORD)(g->fh + 2);
    DrawBevelBox(rp, l, t, w, h, GT_VisualInfo, (ULONG)g->vi, GTBB_Recessed, TRUE, TAG_DONE);
    SetAPen(rp, g->dri->dri_Pens[FILLPEN]);
    if (g->pair_pct > 0)
        RectFill(rp, (WORD)(l + 2), (WORD)(t + 1), (WORD)(l + 2 + (w - 4) * g->pair_pct / 100), (WORD)(t + h - 2));
}

void bc_gui_pairing(bc_gui *g, const char *receiver, int percent)
{
    struct NewGadget ng;
    struct Gadget *gad;
    WORD w = 40 * 8, top;
    if (percent < 0) { close_win(&g->pairing); return; }
    g->pair_pct = percent;
    if (g->pairing.w) { draw_bar(g); return; }
    sprintf(g->pair_text, bc_str(MSG_PAIRING_TEXT), receiver ? receiver : "");
    gad = CreateContext(&g->pairing.glist);
    ng_init(g, &ng, 4, 4, w, (WORD)(g->fh + 2), NULL, 0, 0);
    g->g_p_text = gad = CreateGadget(TEXT_KIND, gad, &ng, GTTX_Text, (ULONG)g->pair_text, TAG_DONE);
    top = (WORD)(16 + 2 * g->fh);
    ng_init(g, &ng, (WORD)(w - tlen(g, bc_str(MSG_CANCEL)) - 24), top, (WORD)(tlen(g, bc_str(MSG_CANCEL)) + 24),
            (WORD)(g->fh + 6), bc_str(MSG_CANCEL), G_P_CANCEL, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    if (!gad) { close_win(&g->pairing); return; }
    open_win(g, &g->pairing, (WORD)((g->scr->Width - w) / 2), (WORD)(g->scr->Height / 3), (WORD)(w + 8),
             (WORD)(top + g->fh + 10), bc_str(MSG_POPUP_TITLE), BUTTONIDCMP);
    draw_bar(g);
}

static const char *kind_labels[5];

static void open_address(bc_gui *g)
{
    struct NewGadget ng;
    struct Gadget *gad;
    WORD lw = 0, w = 36 * 8, top = 4, i;
    const char *lab[4];
    if (g->addr.w) { WindowToFront(g->addr.w); return; }
    lab[0] = bc_str(MSG_ADDR_NAME); lab[1] = bc_str(MSG_ADDR_ADDRESS);
    lab[2] = bc_str(MSG_ADDR_PORT); lab[3] = bc_str(MSG_ADDR_KIND);
    for (i = 0; i < 4; i++) { WORD t = tlen(g, lab[i]); if (t > lw) lw = t; }
    lw = (WORD)(lw + 12);
    kind_labels[0] = bc_str(MSG_KIND_CHOICE_ATV); kind_labels[1] = bc_str(MSG_KIND_CHOICE_HOMEPOD);
    kind_labels[2] = bc_str(MSG_KIND_CHOICE_AP1); kind_labels[3] = bc_str(MSG_KIND_CHOICE_AP1PW);
    kind_labels[4] = NULL;
    gad = CreateContext(&g->addr.glist);
    ng_init(g, &ng, lw, top, (WORD)(w - lw), (WORD)(g->fh + 6), lab[0], G_A_NAME, PLACETEXT_LEFT);
    g->g_a_name = gad = CreateGadget(STRING_KIND, gad, &ng, GTST_MaxChars, 40, TAG_DONE);
    top = (WORD)(top + g->fh + 10);
    ng_init(g, &ng, lw, top, (WORD)(w - lw), (WORD)(g->fh + 6), lab[1], G_A_ADDR, PLACETEXT_LEFT);
    g->g_a_addr = gad = CreateGadget(STRING_KIND, gad, &ng, GTST_MaxChars, 60, TAG_DONE);
    top = (WORD)(top + g->fh + 10);
    ng_init(g, &ng, lw, top, (WORD)(8 * 8), (WORD)(g->fh + 6), lab[2], G_A_PORT, PLACETEXT_LEFT);
    g->g_a_port = gad = CreateGadget(INTEGER_KIND, gad, &ng, GTIN_Number, 7000, GTIN_MaxChars, 5, TAG_DONE);
    top = (WORD)(top + g->fh + 10);
    ng_init(g, &ng, lw, top, (WORD)(w - lw), (WORD)(g->fh + 6), lab[3], G_A_KIND, PLACETEXT_LEFT);
    g->g_a_kind = gad = CreateGadget(CYCLE_KIND, gad, &ng, GTCY_Labels, (ULONG)kind_labels, TAG_DONE);
    top = (WORD)(top + g->fh + 14);
    ng_init(g, &ng, 4, top, (WORD)(tlen(g, bc_str(MSG_SAVE)) + 24), (WORD)(g->fh + 6), bc_str(MSG_SAVE), G_A_SAVE, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    ng_init(g, &ng, (WORD)(w - tlen(g, bc_str(MSG_CANCEL)) - 24), top, (WORD)(tlen(g, bc_str(MSG_CANCEL)) + 24),
            (WORD)(g->fh + 6), bc_str(MSG_CANCEL), G_A_CANCEL, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    if (!gad) { close_win(&g->addr); return; }
    open_win(g, &g->addr, (WORD)((g->scr->Width - w) / 2), (WORD)(g->scr->Height / 4), (WORD)(w + 8),
             (WORD)(top + g->fh + 10), bc_str(MSG_ADDR_TITLE), STRINGIDCMP | INTEGERIDCMP | CYCLEIDCMP | BUTTONIDCMP);
}

/* The error requester is not modal: the commodity keeps running while it is
 * open; bc_gui_handle closes it when it is answered. */
static void close_error(bc_gui *g)
{
    if (g->err_w) { FreeSysRequest(g->err_w); g->err_w = NULL; }
}

void bc_gui_error(bc_gui *g, int msg_id, const char *detail)
{
    struct EasyStruct es;
    close_error(g);
    es.es_StructSize = sizeof es;
    es.es_Flags = 0;
    es.es_Title = (STRPTR)bc_str(MSG_POPUP_TITLE);
    es.es_TextFormat = (STRPTR)"%s\n%s";
    es.es_GadgetFormat = (STRPTR)bc_str(MSG_OK);
    g->err_w = BuildEasyRequest(g->popup.w, &es, 0, (ULONG)bc_str(msg_id), (ULONG)(detail ? detail : ""));
    if (g->err_w == (struct Window *)1) g->err_w = NULL;     /* no window could be opened */
}

/* ------------------------------------------------------------ about */

static void add_line(bc_gui *g, int *n, const char *text)
{
    if (*n >= ABOUT_LINES) return;
    strncpy(g->line_text[*n], text, 79);
    g->line_text[*n][79] = 0;
    g->line_nodes[*n].ln_Name = g->line_text[*n];
    AddTail(&g->lines, &g->line_nodes[*n]);
    (*n)++;
}

static void about_lines(bc_gui *g)
{
    char t[120];
    int n = 0;
    struct Node *dev;
    NewList(&g->lines);
    switch (g->about_page) {
    case 0:
        add_line(g, &n, "BoingCast " BC_VERSION " (" BC_DATE ", " BC_COMMIT ")");
        add_line(g, &n, "Sends the Amiga's sound to AirPlay 2 receivers.");
        add_line(g, &n, "(c) 2026 Andreas Wendorf. Apache License 2.0.");
        add_line(g, &n, "github.com/akustikrausch/boingcast");
        add_line(g, &n, "");
        add_line(g, &n, "AirPlay engine: airplay2-sender-cpp by Andreas Wendorf");
        add_line(g, &n, "  github.com/akustikrausch/airplay2-sender-cpp");
        add_line(g, &n, "");
        add_line(g, &n, "Third-party parts (details in NOTICE):");
        add_line(g, &n, "  pyatv, pair_ap (MIT), ed25519 (zlib), poly1305-donna");
        add_line(g, &n, "");
        add_line(g, &n, "Not affiliated with or endorsed by Apple Inc.");
        add_line(g, &n, "AirPlay, Apple TV, HomePod, HomeKit, macOS are");
        add_line(g, &n, "trademarks of Apple Inc.");
        break;
    case 1:
        sprintf(t, "Kickstart %u.%u", (unsigned)SysBase->LibNode.lib_Version, (unsigned)SysBase->SoftVer);
        add_line(g, &n, t);
        {
            UWORD f = SysBase->AttnFlags;
            const char *cpu = (f & (1U << 10)) ? "68080" : (f & (1U << 7)) ? "68060" : (f & (1U << 3)) ? "68040" :
                              (f & (1U << 2)) ? "68030" : (f & (1U << 1)) ? "68020" : (f & 1) ? "68010" : "68000";
            sprintf(t, "CPU %s%s", cpu, (f & (1U << 4)) || (f & (1U << 6)) ? " with FPU" : "");
            add_line(g, &n, t);
        }
        sprintf(t, "Chip %lu KB free, other %lu KB free", (unsigned long)(AvailMem(MEMF_CHIP) / 1024),
                (unsigned long)(AvailMem(MEMF_FAST) / 1024));
        add_line(g, &n, t);
        Forbid();
        dev = FindName(&SysBase->DeviceList, (STRPTR)"ahi.device");
        if (dev) sprintf(t, "AHI %u.%u", (unsigned)((struct Library *)dev)->lib_Version,
                         (unsigned)((struct Library *)dev)->lib_Revision);
        else strcpy(t, "AHI not running");
        Permit();
        add_line(g, &n, t);
        add_line(g, &n, "Crypto routines (fastest correct one):");
        {   /* "chacha=X poly=Y mont=Z" -> one line each */
            const char *k = g->info.kernels ? g->info.kernels : "";
            const char *names[3] = { "  ChaCha20: ", "  Poly1305: ", "  Montgomery: " };
            int i;
            for (i = 0; i < 3; i++) {
                const char *eq = strchr(k, '='), *sp;
                size_t l;
                if (!eq) break;
                sp = strchr(eq, ' ');
                l = sp ? (size_t)(sp - eq - 1) : strlen(eq + 1);
                strcpy(t, names[i]);
                strncat(t, eq + 1, l < 30 ? l : 30);
                add_line(g, &n, t);
                k = sp ? sp + 1 : "";
            }
        }
        sprintf(t, "Receiver search: %s", g->info.how && g->info.how[0] ? g->info.how : "not yet");
        add_line(g, &n, t);
        break;
    case 2:
        status_text(g);
        add_line(g, &n, g->status);
        if (g->info.active >= 0 && g->info.active < g->info.count) {
            const bc_mdns_receiver *r = &g->info.list[g->info.active];
            sprintf(t, "%s, %s", r->model, kind_text(r));
            add_line(g, &n, t);
            sprintf(t, "%lu.%lu.%lu.%lu:%u", (unsigned long)(r->ip >> 24), (unsigned long)((r->ip >> 16) & 255),
                    (unsigned long)((r->ip >> 8) & 255), (unsigned long)(r->ip & 255),
                    (unsigned)bc_mdns_receiver_port(r));
            add_line(g, &n, t);
        }
        sprintf(t, "Packets %lu, resent %lu, underruns %lu, not sent %lu", g->info.packets,
                g->info.retransmits, g->info.underruns, g->info.not_sent);
        add_line(g, &n, t);
        sprintf(t, "%s %d", bc_str(MSG_VOLUME), g->info.volume);
        add_line(g, &n, t);
        break;
    default:
        sprintf(t, "Hotkey: %s", g->info.hotkey ? g->info.hotkey : "ctrl alt b");
        add_line(g, &n, t);
        add_line(g, &n, "This window: Tab or Space next page, 1-4 a page, Esc close");
        add_line(g, &n, "");
        add_line(g, &n, "ARexx port BOINGCAST:");
        add_line(g, &n, "  LIST - the receivers found");
        add_line(g, &n, "  CONNECT name|address - start streaming");
        add_line(g, &n, "  PLAY file.wav - stream a file");
        add_line(g, &n, "  PIN code - the code an Apple TV shows");
        add_line(g, &n, "  VOLUME [0..100] - set or read the volume");
        add_line(g, &n, "  SHOW - the popup, ABOUT [1-4] - this window");
        add_line(g, &n, "  STOP, STATUS, QUIT");
        break;
    }
}

static const char *page_labels[5];

static void copy_about(bc_gui *g)
{
    struct MsgPort *mp = CreateMsgPort();
    struct IOClipReq *io = mp ? (struct IOClipReq *)CreateIORequest(mp, sizeof *io) : NULL;
    char text[3200];
    size_t n = 0;
    int page, i, old = g->about_page;
    if (!io || OpenDevice((STRPTR)"clipboard.device", 0, (struct IORequest *)io, 0)) goto out;
    for (page = 0; page < 4; page++) {
        g->about_page = page;
        about_lines(g);
        for (i = 0; i < ABOUT_LINES && g->line_nodes[i].ln_Succ; i++) {
            size_t l = strlen(g->line_text[i]);
            if (n + l + 2 >= sizeof text) break;
            memcpy(text + n, g->line_text[i], l);
            n += l;
            text[n++] = '\n';
        }
        text[n++] = '\n';
    }
    g->about_page = old;
    about_lines(g);
    {
        ULONG hdr[5];
        ULONG len = (ULONG)n, pad = len & 1;
        hdr[0] = 0x464F524DUL; hdr[1] = 12 + len + pad; hdr[2] = 0x46545854UL;   /* FORM, FTXT */
        hdr[3] = 0x43485253UL; hdr[4] = len;                                     /* CHRS */
        io->io_Offset = 0;
        io->io_ClipID = 0;
        io->io_Error = 0;
        io->io_Command = CMD_WRITE;
        io->io_Data = (STRPTR)hdr;
        io->io_Length = sizeof hdr;
        DoIO((struct IORequest *)io);
        io->io_Command = CMD_WRITE;
        io->io_Data = (STRPTR)text;
        io->io_Length = len + pad;
        DoIO((struct IORequest *)io);
        io->io_Command = CMD_UPDATE;
        DoIO((struct IORequest *)io);
    }
    CloseDevice((struct IORequest *)io);
out:
    if (io) DeleteIORequest((struct IORequest *)io);
    if (mp) DeleteMsgPort(mp);
}

static void open_about(bc_gui *g)
{
    struct NewGadget ng;
    struct Gadget *gad;
    WORD w = 40 * 8, lh = (WORD)(g->fh * 12 + 4), top;
    int page, i, keep = g->about_page;
    if (g->about.w) { WindowToFront(g->about.w); return; }
    /* as wide as the longest line of any page, in the screen's font */
    for (page = 0; page < 4; page++) {
        g->about_page = page;
        about_lines(g);
        for (i = 0; i < ABOUT_LINES && g->line_nodes[i].ln_Succ; i++) {
            WORD lw = (WORD)(tlen(g, g->line_text[i]) + 40);
            if (lw > w) w = lw;
        }
    }
    g->about_page = keep;
    if (w > g->scr->Width - 60) w = (WORD)(g->scr->Width - 60);
    page_labels[0] = bc_str(MSG_PAGE_BOINGCAST); page_labels[1] = bc_str(MSG_PAGE_AMIGA);
    page_labels[2] = bc_str(MSG_PAGE_CONNECTION); page_labels[3] = bc_str(MSG_PAGE_KEYS);
    page_labels[4] = NULL;
    about_lines(g);
    gad = CreateContext(&g->about.glist);
    ng_init(g, &ng, 4, 4, (WORD)(24 * 8), (WORD)(g->fh + 6), NULL, G_B_PAGE, 0);
    g->g_b_page = gad = CreateGadget(CYCLE_KIND, gad, &ng, GTCY_Labels, (ULONG)page_labels,
                                     GTCY_Active, g->about_page, TAG_DONE);
    top = (WORD)(g->fh + 14);
    ng_init(g, &ng, 4, top, w, lh, NULL, G_B_TEXT, 0);
    g->g_b_text = gad = CreateGadget(LISTVIEW_KIND, gad, &ng, GTLV_Labels, (ULONG)&g->lines,
                                     GTLV_ReadOnly, TRUE, TAG_DONE);
    top = (WORD)(top + lh + 6);
    ng_init(g, &ng, 4, top, (WORD)(tlen(g, bc_str(MSG_COPY)) + 24), (WORD)(g->fh + 6), bc_str(MSG_COPY), G_B_COPY, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    ng_init(g, &ng, (WORD)(w - tlen(g, bc_str(MSG_CLOSE)) - 24), top, (WORD)(tlen(g, bc_str(MSG_CLOSE)) + 24),
            (WORD)(g->fh + 6), bc_str(MSG_CLOSE), G_B_CLOSE, PLACETEXT_IN);
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);
    if (!gad) { close_win(&g->about); return; }
    open_win(g, &g->about, (WORD)((g->scr->Width - w) / 2), (WORD)(g->scr->Height / 5), (WORD)(w + 8),
             (WORD)(top + g->fh + 10), bc_str(MSG_ABOUT_TITLE), CYCLEIDCMP | LISTVIEWIDCMP | BUTTONIDCMP);
}

static void refresh_about(bc_gui *g)
{
    if (!g->about.w) return;
    GT_SetGadgetAttrs(g->g_b_text, g->about.w, NULL, GTLV_Labels, ~0UL, TAG_DONE);
    about_lines(g);
    GT_SetGadgetAttrs(g->g_b_text, g->about.w, NULL, GTLV_Labels, (ULONG)&g->lines, TAG_DONE);
}

void bc_gui_about(bc_gui *g, int page)
{
    if (page >= 0 && page < 4) g->about_page = page;
    open_about(g);
    if (g->about.w) {
        GT_SetGadgetAttrs(g->g_b_page, g->about.w, NULL, GTCY_Active, g->about_page, TAG_DONE);
        refresh_about(g);
    }
}

/* ------------------------------------------------------------ open/close */

bc_gui *bc_gui_open(bc_bool button)
{
    bc_gui *g;
    GfxBase = (struct GfxBase *)OpenLibrary((STRPTR)"graphics.library", 37);
    GadToolsBase = OpenLibrary((STRPTR)"gadtools.library", 37);
    WorkbenchBase = OpenLibrary((STRPTR)"workbench.library", 37);
    if (!GfxBase || !GadToolsBase) return NULL;
    g = (bc_gui *)AllocVec(sizeof *g, MEMF_ANY | MEMF_CLEAR);
    if (!g) return NULL;
    g->want_button = button;
    g->info.active = -1;
    g->info.volume = 100;
    g->scr = LockPubScreen(NULL);
    if (!g->scr) { FreeVec(g); return NULL; }
    g->dri = GetScreenDrawInfo(g->scr);
    g->vi = GetVisualInfo(g->scr, TAG_DONE);
    g->ta = g->scr->Font;
    g->fh = g->scr->Font ? g->scr->Font->ta_YSize : 8;
    g->pen_orange = ObtainBestPen(g->scr->ViewPort.ColorMap, 0xCCCCCCCCUL, 0x66666666UL, 0x00000000UL,
                                  OBP_Precision, PRECISION_GUI, OBP_FailIfBad, TRUE, TAG_DONE);
    g->pen_blue = ObtainBestPen(g->scr->ViewPort.ColorMap, 0x33333333UL, 0x66666666UL, 0xCCCCCCCCUL,
                                OBP_Precision, PRECISION_GUI, OBP_FailIfBad, TRUE, TAG_DONE);
    g->pen_dim = ObtainBestPen(g->scr->ViewPort.ColorMap, 0x88888888UL, 0x88888888UL, 0x8C8C8C8CUL,
                               OBP_Precision, PRECISION_GUI, OBP_FailIfBad, TRUE, TAG_DONE);
    g->pen_red = ObtainBestPen(g->scr->ViewPort.ColorMap, 0xC8C8C8C8UL, 0x28282828UL, 0x28282828UL,
                               OBP_Precision, PRECISION_GUI, OBP_FailIfBad, TRUE, TAG_DONE);
    if (button) open_button(g);
    g->appport = CreateMsgPort();
    if (WorkbenchBase && g->appport)
        g->menu = AddAppMenuItem(0, 0, (STRPTR)bc_str(MSG_MENU_ITEM), g->appport, TAG_DONE);
    return g;
}

void bc_gui_appicon(bc_gui *g, bc_bool on)
{
    if (!on) {
        if (g->appicon) RemoveAppIcon(g->appicon);
        if (g->icon) FreeDiskObject(g->icon);
        g->appicon = NULL;
        g->icon = NULL;
        return;
    }
    if (g->appicon || !WorkbenchBase || !g->appport || !IconBase) return;
    g->icon = GetDiskObject((STRPTR)"PROGDIR:BoingCast");
    if (!g->icon) g->icon = GetDefDiskObject(WBTOOL);
    if (!g->icon) return;
    g->icon->do_CurrentX = (LONG)NO_ICON_POSITION;
    g->icon->do_CurrentY = (LONG)NO_ICON_POSITION;
    g->appicon = AddAppIcon(1, 0, (STRPTR)"BoingCast", g->appport, 0, g->icon, TAG_DONE);
}

void bc_gui_address(bc_gui *g)
{
    open_address(g);
}

void bc_gui_close_windows(bc_gui *g)
{
    close_win(&g->popup);
    close_win(&g->pin);
    close_win(&g->pairing);
    close_win(&g->addr);
    close_win(&g->about);
    close_error(g);
    draw_button(g, BC_FALSE);
}

void bc_gui_close(bc_gui *g)
{
    if (!g) return;
    close_win(&g->popup);
    close_win(&g->pin);
    close_win(&g->pairing);
    close_win(&g->addr);
    close_win(&g->about);
    close_error(g);
    if (g->button) CloseWindow(g->button);
    if (g->bar_bg) FreeBitMap(g->bar_bg);
    if (g->menu) RemoveAppMenuItem(g->menu);
    bc_gui_appicon(g, BC_FALSE);
    if (g->appport) {
        struct Message *m;
        while ((m = GetMsg(g->appport)) != NULL) ReplyMsg(m);
        DeleteMsgPort(g->appport);
    }
    if (g->pen_orange >= 0) ReleasePen(g->scr->ViewPort.ColorMap, (ULONG)g->pen_orange);
    if (g->pen_blue >= 0) ReleasePen(g->scr->ViewPort.ColorMap, (ULONG)g->pen_blue);
    if (g->pen_dim >= 0) ReleasePen(g->scr->ViewPort.ColorMap, (ULONG)g->pen_dim);
    if (g->pen_red >= 0) ReleasePen(g->scr->ViewPort.ColorMap, (ULONG)g->pen_red);
    if (g->vi) FreeVisualInfo(g->vi);
    if (g->dri) FreeScreenDrawInfo(g->scr, g->dri);
    UnlockPubScreen(NULL, g->scr);
    FreeVec(g);
    if (WorkbenchBase) CloseLibrary(WorkbenchBase);
    if (GadToolsBase) CloseLibrary(GadToolsBase);
    if (GfxBase) CloseLibrary((struct Library *)GfxBase);
}

ULONG bc_gui_signals(bc_gui *g)
{
    ULONG m = 0;
    if (g->button) m |= 1UL << g->button->UserPort->mp_SigBit;
    if (g->popup.w) m |= 1UL << g->popup.w->UserPort->mp_SigBit;
    if (g->pin.w) m |= 1UL << g->pin.w->UserPort->mp_SigBit;
    if (g->pairing.w) m |= 1UL << g->pairing.w->UserPort->mp_SigBit;
    if (g->addr.w) m |= 1UL << g->addr.w->UserPort->mp_SigBit;
    if (g->about.w) m |= 1UL << g->about.w->UserPort->mp_SigBit;
    if (g->appport) m |= 1UL << g->appport->mp_SigBit;
    if (g->err_w) m |= 1UL << g->err_w->UserPort->mp_SigBit;
    return m;
}

void bc_gui_update(bc_gui *g, const bc_gui_info *info)
{
    bc_engine_state old = g->info.state;
    g->info = *info;
    if (old != info->state || !g->button) draw_button(g, g->popup.w != NULL);
    refresh_popup(g);
    refresh_about(g);
}

/* One window's messages; returns 1 with an action. */
static int handle_win(bc_gui *g, win *x, int which, bc_gui_action *a)
{
    struct IntuiMessage *m;
    int got = 0;
    bc_bool close = BC_FALSE;
    if (!x->w) return 0;
    while (!got && (m = GT_GetIMsg(x->w->UserPort)) != NULL) {
        ULONG cls = m->Class;
        UWORD code = m->Code;
        struct Gadget *gad = (struct Gadget *)m->IAddress;
        GT_ReplyIMsg(m);
        if (cls == IDCMP_REFRESHWINDOW) {
            GT_BeginRefresh(x->w);
            GT_EndRefresh(x->w, TRUE);
            if (which == 2) draw_bar(g);
            if (which == 1) draw_pin_head(g);
            continue;
        }
        if (cls == IDCMP_INTUITICKS) {
            if (which == 1 && pin_complete(g)) {      /* four digits: pair */
                a->act = BC_ACT_PIN;
                strncpy(a->text, (const char *)((struct StringInfo *)g->g_pin->SpecialInfo)->Buffer, sizeof a->text - 1);
                close = BC_TRUE;
                got = 1;
                break;
            }
            continue;
        }
        if (cls == IDCMP_CLOSEWINDOW || (cls == IDCMP_VANILLAKEY && code == 27) ||
            (which == 0 && cls == IDCMP_INACTIVEWINDOW && !g->addr.w && !g->about.w)) {
            close = BC_TRUE;
            if (which == 1) { a->act = BC_ACT_CANCEL_PAIRING; got = 1; }
            if (which == 2) { a->act = BC_ACT_CANCEL_PAIRING; got = 1; }
            break;
        }
        /* About: Tab or Space for the next page, 1-4 for a page directly. */
        if (cls == IDCMP_VANILLAKEY && which == 4 &&
            (code == 9 || code == ' ' || (code >= '1' && code <= '4'))) {
            g->about_page = code >= '1' ? code - '1' : (g->about_page + 1) % 4;
            GT_SetGadgetAttrs(g->g_b_page, x->w, NULL, GTCY_Active, g->about_page, TAG_DONE);
            refresh_about(g);
            continue;
        }
        if (cls == IDCMP_VANILLAKEY && code == 13 && which == 1) {
            cls = IDCMP_GADGETUP;
            gad = NULL;
            code = 0;
            a->act = BC_ACT_PIN;
            strncpy(a->text, (const char *)((struct StringInfo *)g->g_pin->SpecialInfo)->Buffer, sizeof a->text - 1);
            close = BC_TRUE;
            got = 1;
            break;
        }
        if (cls != IDCMP_GADGETUP && !(cls == IDCMP_MOUSEMOVE && gad && gad->GadgetID == G_VOLUME))
            continue;
        if (!gad) continue;
        switch (gad->GadgetID) {
        case G_LIST:
            if (code < g->info.count) { a->act = BC_ACT_CONNECT; a->index = code; got = 1; }
            else if (g->info.count == 0 && code == 1) open_address(g);   /* "-> Address..." */
            break;
        case G_VOLUME: a->act = BC_ACT_VOLUME; a->value = code; got = 1; break;
        case G_MIRROR:
            a->act = BC_ACT_MIRROR;
            a->value = (gad->Flags & GFLG_SELECTED) ? 1 : 0;
            got = 1;
            break;
        case G_STOP: a->act = BC_ACT_STOP; got = 1; break;
        case G_SEARCH: a->act = BC_ACT_SEARCH; got = 1; break;
        case G_ADDRESS: open_address(g); break;
        case G_ABOUT: open_about(g); break;
        case G_PIN:
            if (code == 27) {                  /* Esc in the field */
                a->act = BC_ACT_CANCEL_PAIRING;
                close = BC_TRUE;
                got = 1;
                break;
            }
            if (code == 9) break;              /* Tab: just left the field */
            /* fall through: Return */
        case G_PAIR:
            a->act = BC_ACT_PIN;
            strncpy(a->text, (const char *)((struct StringInfo *)g->g_pin->SpecialInfo)->Buffer, sizeof a->text - 1);
            close = BC_TRUE;
            got = 1;
            break;
        case G_CANCEL: case G_P_CANCEL:
            a->act = BC_ACT_CANCEL_PAIRING;
            close = BC_TRUE;
            got = 1;
            break;
        case G_A_SAVE:
            a->act = BC_ACT_ADD_RECEIVER;
            strncpy(a->text, (const char *)((struct StringInfo *)g->g_a_name->SpecialInfo)->Buffer, sizeof a->text - 1);
            strncpy(a->addr, (const char *)((struct StringInfo *)g->g_a_addr->SpecialInfo)->Buffer, sizeof a->addr - 1);
            a->port = (int)((struct StringInfo *)g->g_a_port->SpecialInfo)->LongInt;
            {
                ULONG k = 0;
                GT_GetGadgetAttrs(g->g_a_kind, g->addr.w, NULL, GTCY_Active, (ULONG)&k, TAG_DONE);
                a->kind = (int)k;
            }
            close = BC_TRUE;
            got = 1;
            break;
        case G_A_CANCEL: close = BC_TRUE; break;
        case G_B_PAGE: g->about_page = code; refresh_about(g); break;
        case G_B_COPY: copy_about(g); break;
        case G_B_CLOSE: close = BC_TRUE; break;
        default: break;
        }
    }
    if (close) {
        close_win(x);
        if (which == 0) draw_button(g, BC_FALSE);
    }
    return got;
}

int bc_gui_handle(bc_gui *g, bc_gui_action *a)
{
    memset(a, 0, sizeof *a);
    if (g->have_pending) {
        *a = g->pending;
        g->have_pending = BC_FALSE;
        return 1;
    }
    if (g->button) {
        struct IntuiMessage *m;
        while ((m = (struct IntuiMessage *)GetMsg(g->button->UserPort)) != NULL) {
            bc_bool down = m->Class == IDCMP_MOUSEBUTTONS && m->Code == SELECTDOWN;
            ReplyMsg((struct Message *)m);
            if (down) {
                if (g->popup.w) { close_win(&g->popup); draw_button(g, BC_FALSE); }
                else bc_gui_popup(g);
            }
        }
    }
    if (g->appport) {
        struct AppMessage *m;
        while ((m = (struct AppMessage *)GetMsg(g->appport)) != NULL) {
            bc_bool play = BC_FALSE;
            /* a file dropped on the icon. Workbench sends the folder's lock
             * and the name; other desktops (Directory Opus) may send no lock
             * and the whole path as the name. */
            if (m->am_NumArgs > 0 && m->am_ArgList) {
                struct WBArg *wa = &m->am_ArgList[0];
                a->path[0] = 0;
                if (wa->wa_Lock) {
                    if (NameFromLock(wa->wa_Lock, (STRPTR)a->path, sizeof a->path) &&
                        (!wa->wa_Name || !wa->wa_Name[0] ||
                         AddPart((STRPTR)a->path, wa->wa_Name, sizeof a->path)))
                        play = BC_TRUE;
                } else if (wa->wa_Name && wa->wa_Name[0]) {
                    strncpy(a->path, (const char *)wa->wa_Name, sizeof a->path - 1);
                    a->path[sizeof a->path - 1] = 0;
                    play = BC_TRUE;
                }
            }
            ReplyMsg((struct Message *)m);
            if (play) { a->act = BC_ACT_PLAY; return 1; }
            bc_gui_popup(g);
        }
    }
    if (g->err_w && SysReqHandler(g->err_w, NULL, FALSE) != -2) close_error(g);
    if (handle_win(g, &g->popup, 0, a)) return 1;
    if (handle_win(g, &g->pin, 1, a)) return 1;
    if (handle_win(g, &g->pairing, 2, a)) return 1;
    if (handle_win(g, &g->addr, 3, a)) return 1;
    if (handle_win(g, &g->about, 4, a)) return 1;
    return 0;
}
