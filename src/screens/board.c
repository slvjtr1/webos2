#include "ui/xline.h"
#include "screens/board.h"
#include "screens/homeedit.h"
#include "ui/strip.h"
#include "screens/btrailer.h"
#include "core/notify.h"
#include "core/live.h"
#include "core/store.h"
#include "core/homeslots.h"
#include "ui/livewall.h"
#include "screens/livepeek.h"
#include "screens/saver.h"
#include "core/keys.h"
#include "core/i18n.h"
#include "core/tmdb.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/gfx.h"
#include "ui/shared.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/widgets.h"
#include "ui/sound.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <time.h>
#include "core/hit.h"
#include "core/taste.h"
#include "screens/tasteoffer.h"
#include "screens/player.h"
#include "screens/lib.h"

#define MAXROWS 128 /* every installed catalog has its row (the answers' tokens carry the row in 7 bits) */
#define FEAT_ROW (MAXROWS - 1) /* a token's row for a spotlight title */
#define ROWS_TOP 478.0f             /* a focused row ends ~80 px above the bottom edge */
#define HERO_X 48.0f
#define HERO_Y 100.0f
#define HERO_W (SB_W * 0.52f)
/* the boards' cards: fewer, bigger (about five and a half across, one row in full view) */
#define RC_W 300.0f
#define RC_H 450.0f
#define RW_W 500.0f
#define RW_H 281.0f
#define RGAP 28.0f
#define GC_W 200.0f          /* Discover's grid: smaller than a row's posters (180 x 270 until 2026-11-08: a touch bigger, the user; still 8 a line) */
#define GC_H 300.0f
#define FILT_H 104.0f        /* Discover's filter strip (it stays put above the grid) */
#define DESC_PX 27
#define DESC_LH (27 * 1.5f)
#define TREND_Y 122.0f      /* Discover: the spotlight's "Trending now", fixed just under the bar's tabs */
#define DD_PX 25            /* Discover's face: its description a size down */
#define DD_LH (25 * 1.45f)
#define META_PX 25
/* cp: each card's resolved picture and words beside its item (cpSt 0 not yet, 1 final, 2 its translation may still
   come); pf: the ranges last fetched ahead (per call site), fetched again only when they move or a picture changes */
typedef struct { char title[96]; ItemList items; int col, wide, lcat, label, hidden, closing, filt, round, grid; double moveAt; float moveOff; short oldIdx[48]; /* moveAt: its cards gliding from where they were (oldIdx: each one's place before, -1 new; moveOff: the row's scroll then) */ /* grid: one line of Discover's listing (no title) */ /* round: Home's live row (badges) */ /* filt: Discover's filter strip */ float hk, k; double closeAt; /* k: Home's size (homeScale), 1 elsewhere */ char key[80]; int shelved; /* key: its place in Home's layout; shelved: hidden by the person (shown only while editing) */ Tween off, a; FocusPop pop; int popCol; Nudge nudge; double locAt;
  Item *gone; short goneIdx[8]; int ngone, opening; double goneAt, openAt; float goneOff; /* cards just taken out: fading and shrinking where they stood (the row's scroll then) as the rest glide into their places; opening: a row just come, growing in */
  CardPrep *cp; unsigned char *cpSt; int ncp; unsigned cpGen, cpLg; int pf[3][2]; unsigned char pfWait[3];
  /* a catalog that pages: where its next page starts (the items its addon sent so far), one page asked at a time */
  CatalogDef def; int hasDef, skipAt, skipAlt, more, paging; double pageAt; int retries; double retryAt;
  unsigned char shape, answered, cpLand, home, ukSet, dim; Tween uk, fc; } Row; /* (dim: hidden by the person, made and shown dimmed only while Arrange rows is open) */ /* shape: a layout's own (SH_*); answered: its catalog has answered; cpLand: its cards prepared with landscape art; home: one of Home's rows (its layout applies); uk: Unfold's opening (0 compact, 1 the stage); fc: the column its unit is at, as drawn (gliding from card to card) */ /* skipAlt: the offset to try instead when the first next page brought nothing new (an addon that pages only by its page size) */
#define NFEAT 12 /* (For you's picks, or the trending titles when there are none yet) */
/* what the hero shows: put in while it is invisible, all together */
typedef struct { char id[SB_ID], type[24], name[256], metaName[256], metaLine[96], desc[1024], logo[512]; int wait; unsigned sig; } HeroView;
/* what the drawing measures in the view, made once per view (and language): wrap counts, the meta line */
typedef struct { unsigned ver, lg; int spot, discName, discDesc, homeName, st, lyName; MetaParts mp, mpL; } HeroLay; /* (lyName, mpL: the layout's name lines and facts) */
typedef struct {
  int kind;                       /* 0 home, 1 disc */
  Row rows[MAXROWS]; int n, rowIdx, built; unsigned gen, libVer, adSig; /* (adSig: the addons on, for the profile in use, when its rows were asked for: core/stremio.c sb_addons_sig) */
  /* Discover's spotlight: this year's films and the trending series, alternating; it moves on every 4 s */
  Item feat[NFEAT]; int nfeat, featIdx, featOn, featLoad, featGotM, featGotS; ItemList featM, featS; double featAt, featArmAt; int swDir; /* featArmAt: when its timer started (the current dot fills up to featAt); swDir: the way the last move went */
  Tween spotY, rowsA, spotA, dotsA, dotW[NFEAT]; int heroSpot, dotsWant; double dotsGo; char scoped[SB_ID];
  Tween hostY; Timer1 fade; Nudge nudge; int ptrHold, holdRow; /* the pointer moves the focus: the rows stay where they are (as for holdRow) until a key */
  double heroAt, fadeHold; int heroPending, fastBg; /* fadeHold: the fade-in waits (a moment at most) for the whole description */
  /* the hero, in one path: fade out, gather (details, translation, logo: 0.45 s at most), put in, fade in; anything
     better that arrives later comes in with one more fade */
  Item hero; int heroSet, heroShown, heroPhase; Tween heroA; double heroT0, laterAt, putAt; float heroFo; HeroView view; Tween logoIn; TmdbWait hw; int aheadDone;
  /* the view is compared with what it would be now only when something it reads moved: the hero item (heroVer), its
     translation, its logo's state */
  unsigned heroVer, inVer, viewVer; const void *inL, *inLn, *inLo, *inLl; char inLogo[512]; int inSt, inWait; HeroLay lay;
  /* the title shown, as it was put in: its card (progress, episode), the line over its name (its row, episode, time
     left), its place in its row (the layouts' words read these) */
  Item viewIt; char kick[200], kickU[200], vEp[24], vLeft[64]; int vCol, vN; /* (kickU: Unfold's, an episode's number alone: its row's title is over the row, its time left on a line of its own) */
} Board;
enum { HP_IDLE, HP_GATHER, HP_LATER_WAIT, HP_LATER_OUT };
static Board boards[2];
static Board *cur(void) { return SCR == SCR_HOME ? &boards[0] : SCR == SCR_DISC ? &boards[1] : NULL; }
static int spotOn(Board *b) { return b->kind == 1 && b->featOn; }
static int filtOn(Board *b) { return b->kind == 1 && !b->featOn && b->rowIdx >= 0 && b->rowIdx < b->n && b->rows[b->rowIdx].filt; } /* the filter strip has the focus */
static int spotLike(Board *b) { return spotOn(b) || filtOn(b); } /* the spotlight stays up: on it, or on the strip under its dots */ /* the spotlight has the focus (its titles may still be on the way) */
/* the Appearance studio (see the end of this file): a rail and a card over the real Home; Arrange rows over it all */
static struct { int on, pending, fromSet, cat, inCard, sel, confirm, arr, picked, eye, ai, nsl, ny, cdir; double openAt, restAt, arrAt, trAt;
  Tween pill, rk, ry, cy, ch, cf, inK, fx, fy, fw, fh, fr, ff, ak, lift, scroll, swk, rest; HomeSlot sl[MAXROWS + 3]; char ykey[MAXROWS + 3][80]; Tween yT[MAXROWS + 3], fT[MAXROWS + 3], eT[MAXROWS + 3], dT[MAXROWS + 3]; double hidAt[MAXROWS + 3]; } ED; /* (dT: a row hidden, eased; hidAt: when it was turned, for its eye's pop) */
/* (pill: the top bar making way; rk: the rail and card in; ry: the rail's lit stop; cy, ch: the card's top and height; cf: its words fading in;
   inK: the focus in the card; f*: the focus light's box, corner and fill; ak: Arrange rows over Home; sl: its strips (every row Home can have);
   yT, fT, eT: each strip's place, focus and eye focus) */
static void home_size_tick(float dt);
static void st_rest_ring(float x, float y, float w, float h, float r, int ring);
static int arrSnap;
static int editing(const Board *b) { return b->kind == 0 && (ED.arr || ED.ak.v > 0.001f); } /* (Arrange rows showing) */
static int focusOn(Board *b) { return cur() == b && !topNav.active && !spotOn(b) && !(b->kind == 0 && ED.on); } /* (the studio open: Home's focus rests where it is, a quiet ring) */
#define RD_D 178.0f /* a live badge's diameter */
static float RK(const Row *r) { return r->k > 0 ? r->k : 1; }
/* ---- Home's layouts (homeStyle, a person's): 0 Classic, 1 Cinema, 3 Unfold (2 was Billboard, dropped 2026-11-20: a
   stored 2 reads as Classic; the numbers stay so nothing stored needs moving). Their numbers are at 100% (homeScale
   scales the cards and their gaps). Cinema: the art the whole screen, the words low on the left, ONE shelf of 16:9 cards
   pinned at the foot that swaps in place; Unfold: no hero and no backdrop, every row compact; the focused card opens right
   where it stands into one 1180x360 unit (its art, logo, facts and words), its neighbours making room ---- */
/* The Appearance studio (the end of this file) holds no copy of any layout: its Layout choices are these layouts' names and
   preview the real Home re-flowed into them (store_preview of homeStyle: style_shown() below), Size runs home_size_tick,
   Arrange rows' small cards are these rows' own pictures. A change to a layout here shows in the studio as it is. */
enum { LY_CLASSIC, LY_CINEMA, LY_UNFOLD = 3 }; /* (2: Billboard's, gone) */
static int style_shown(void);
static int LY(const Row *r) { return r->home ? style_shown() : 0; } /* (the layout drawn: it changes while the page has dipped out) */
/* a row drawn with 16:9 cards: Continue Watching and Upcoming (wide), and a catalog whose addon gives landscape art
   (posterShape "landscape", #116: lcat), except in Cinema, whose catalogs are 16:9 already in their own way */
#define WIDE(r) ((r)->wide || ((r)->lcat && LY(r) != LY_CINEMA))
#define BL(px) ((px) * 0.97f) /* a line's baseline below its top (Inter) */
#define CI_W 336.0f    /* Cinema: every card 16:9, 5 and a peek across */
#define CI_H 189.0f
#define CI_GAP 20.0f
#define CI_RD 150.0f   /* its live badges, 186 apart, centred on the shelf */
#define CI_RSTEP 186.0f
#define CI_FOOT 997.0f /* the shelf's foot (its cards 808-997, its title's baseline 786) */
#define UF_PW 150.0f   /* Unfold: compact rows */
#define UF_PH 225.0f
#define UF_WW 300.0f
#define UF_WH 169.0f
#define UF_RD 120.0f
#define UF_NAMES 62.0f /* a compact badge's name under it: two lines of 20 at most */
#define UF_SW 240.0f   /* the unit (a poster's picture is made at 240x360: the card's and the unit's the same one) */
#define UF_SH 360.0f
#define UF_UW 1180.0f
#define UF_AW 640.0f
#define UF_NW 480.0f   /* a 16:9 row grown: its cards 480x360, their landscape picture cover-cropped (one whole card and the next one's start beside the unit, the unit at its first or second place) */
#define UF_T_ROW 0.41f /* Unfold's motion (its note: uf_row_draw; times before the app's speed, 0.83: 0.34 s seen): a row up or down, the row arrived at growing and opening its card, the one left shrinking, the page gliding: one clock; */
#define UF_T_COL 0.33f  /* the unit going from one card to the next, and the row's scroll under it: one clock (0.27 s seen) */
#define UF_EASE(running) ((running) ? EASE_OUT : EASE_EMPH) /* one curve for all of it; a move started while the last one still runs carries on at speed (no second soft start: a held key never stops and goes) */
#define UF_ART_T 0.24f /* the unit's art (and its frost) coming in over its poster */
/* row shapes beside a layout's own sizes (lay_shapes): a Top 10 (Cinema: a figure in each card's corner) */
enum { SH_NONE, SH_TOP };
/* Unfold's cards: compact (a poster 150x225, a 16:9 card 300x169, a live badge 120) in every row but the focused one,
   whose cards are all as tall as its unit (uk: how far the row has grown): posters 240x360, 16:9 cards 480x360 (their
   landscape picture cover-cropped, made for that size), a live row's badges become 240x360 tiles. One band, nothing under the cards */
static float uf_u(const Row *r) { return clampf(r->uk.v, 0, 1); }
static float uf_h(const Row *r) { float c = r->round ? UF_RD : WIDE(r) ? UF_WH : UF_PH; return c + (UF_SH - c) * uf_u(r); }
static float uf_w(const Row *r) { float c = r->round ? UF_RD : WIDE(r) ? UF_WW : UF_PW; return c + ((WIDE(r) ? UF_NW : UF_SW) - c) * uf_u(r); }
static float uf_step(const Row *r) { return (uf_w(r) + 16 + 4 * uf_u(r)) * RK(r); } /* from one card to the next, as drawn (compact 16 apart, grown 20) */
#define UF_TILE(u) sstep(0.42f, 0.58f, u) /* a live or 16:9 row growing: its compact cards hand over to the grown ones half way, quickly (two logos or two names of one card never seen side by side for long) */
#define UF_HAND(r) ((r)->round ? 0.12f : 0.35f) /* how far a unit opens before it has taken over from its card (a live tile's unit starts as its tile exactly: it takes over at once) */
static float uf_band(const Row *r) { return uf_h(r); } /* the row's band, as it grows */
static int land(const Row *r) { int ly = LY(r); return ly == LY_CINEMA ? !r->round : WIDE(r); } /* landscape art */
static float card_w(const Row *r) { int ly = LY(r);
  if (ly == LY_CINEMA) return (r->round ? CI_RD : CI_W) * RK(r);
  if (ly == LY_UNFOLD) return uf_w(r) * RK(r);
  return (r->round ? RD_D : WIDE(r) ? RW_W : r->grid ? GC_W : RC_W) * RK(r); }
static float card_h(const Row *r) { int ly = LY(r);
  if (ly == LY_CINEMA) return (r->round ? CI_RD : CI_H) * RK(r);
  if (ly == LY_UNFOLD) return uf_h(r) * RK(r);
  return (r->round ? RD_D : WIDE(r) ? RW_H : r->grid ? GC_H : RC_H) * RK(r); }
/* the size a card's picture is made at (drawn scaled to its size: Unfold's unit opens from its card's own picture) */
static float own_w(const Row *r) { if (LY(r) != LY_UNFOLD) return card_w(r) / RK(r); return r->round ? UF_RD : WIDE(r) ? UF_WW : UF_SW; }
static float own_h(const Row *r) { if (LY(r) != LY_UNFOLD) return card_h(r) / RK(r); return r->round ? UF_RD : WIDE(r) ? UF_WH : UF_SH; }
static float tpx_f(const Row *r) { return (LY(r) == LY_UNFOLD ? 26 + 4 * r->uk.v : 30) * RK(r); } /* a layout's row title, as it grows */
static int title_px(const Row *r) { if (LY(r)) { int p = (int)((LY(r) == LY_UNFOLD && r->uk.v < 0.5f ? 26 : 30) * RK(r) + 0.5f); return p < 22 ? 22 : p; }
  int p = (int)(31 * RK(r) + 0.5f); return p < 24 ? 24 : p; } /* (never under 24: read from across the room) */ /* a row's title, at Home's size */
static float GK(const Row *r) { float c = RK(r); return c < 1 ? c - (c - (1 - (1 - c) / 0.75f)) * 0.8f : c; } /* a row's spacing, smaller: most of the way from its cards' size down to the size set (the rows come closer) */
/* from a row's top (its title's) to its cards: the layouts set their titles' baselines (Cinema 22 above the cards, the
   others 20) */
static float cards_dy(const Row *r) { int ly = LY(r); if (!ly) return r->grid ? 18 : 18 * GK(r) + text_line_height(title_px(r)) + 26 * GK(r); return BL(tpx_f(r)) + (ly == LY_CINEMA ? 22 : 20) * RK(r); }
static float row_h(const Row *r) { if (r->filt) return FILT_H; if (r->grid) return 18 + card_h(r) + 34; int ly = LY(r);
  if (ly) { float k = RK(r), band = ly == LY_CINEMA ? CI_H * k : uf_band(r) * k + (r->round ? (ly == LY_UNFOLD ? UF_NAMES : 40) * k * (1 - clampf(r->uk.v * 2, 0, 1)) : 0); /* (a compact badge: its name under it, its room closing as the row opens) */
    float after = ly == LY_UNFOLD ? 66 * k - BL(26 * k) : 60 * k - BL(30 * k); /* (the foot of the cards to the next title's baseline: Cinema 60, Unfold 66) */
    return (cards_dy(r) + band + after) * (r->closing || r->opening ? r->hk : 1); }
  return (18 * GK(r) + text_line_height(title_px(r)) + 26 * GK(r) + card_h(r) + 34 * GK(r) + (r->round ? 44 * RK(r) : 0)) * (r->closing || r->opening ? r->hk : 1); } /* (a live badge: its name under it) */ /* (a row closing: its height goes as the ones under it move up) */
static float step_of(const Row *r) { int ly = LY(r);
  if (ly == LY_CINEMA) return (r->round ? CI_RSTEP : CI_W + CI_GAP) * RK(r);
  if (ly == LY_UNFOLD) return ((r->round ? UF_RD : WIDE(r) ? UF_WW : UF_PW) + 16) * RK(r); /* (the compact step: the row's scroll counts in it, open or not) */
  return card_w(r) + RGAP * RK(r); }
static int grid_cols(void) { return (int)((SB_W - 96 + RGAP) / (GC_W + RGAP)); }
static float row_x0(const Row *r) { if (!r->grid) return 48; int n = grid_cols(); return (SB_W - (n * (GC_W + RGAP) - RGAP)) / 2; } /* (the grid centred under the centred strip) */
static const Item *focused_of(Board *b) { if (spotOn(b) && b->nfeat) return &b->feat[b->featIdx % b->nfeat]; if (b->rowIdx < 0 || b->rowIdx >= b->n) return NULL; Row *r = &b->rows[b->rowIdx]; return r->col < r->items.n ? &r->items.items[r->col] : NULL; }
static int fy_car(const Board *b);
int board_shelf_card(void);
int board_spot_up(void) { Board *b = cur(); return b && b->kind == 1 && b->featOn && !topNav.active && !fy_car(b); } /* (the For you shelf: its posters play their trailers, it never moves on by itself) */

/* ---- rows ---- */
static void prep_free(Row *r) { free(r->cp); free(r->cpSt); r->cp = NULL; r->cpSt = NULL; r->ncp = 0; for (int k = 0; k < 3; k++) { r->pf[k][0] = r->pf[k][1] = -1; r->pfWait[k] = 0; } }
static void row_clear(Row *r) { itemlist_clear(&r->items); prep_free(r); free(r->gone); r->gone = NULL; r->ngone = 0; }
/* ---- Home's layout (a person's: homeLayout {"o": keys in order, "h": keys hidden}, homeScale 40-130, Classic to 100) ---- */
static int home_style(void);
static int scale_max(void) { return home_style() == 0 ? 100 : 130; } /* Classic: never bigger than 100% (its row fills the screen under the whole hero, description and all) */
__attribute__((weak)) int home_edit_available(void) { return 1; }
__attribute__((weak)) int home_rows_only(void) { return 0; } /* (a face whose Edit Home is its rows alone: no Size, no Layout; its Settings row "Arrange rows") */
static float home_k(void) { static unsigned ser = ~0u; static float k = 1; if (!home_edit_available() || home_rows_only()) return 1; if (store_serial() != ser) { ser = store_serial(); int v = atoi(store_get("homeScale", "100")); if (v < 40 || v > 130) v = 100; if (v > scale_max()) v = scale_max(); k = v / 100.0f; } return k; } /* (read again only when the store changed: it is asked every frame) */
/* where Home's rows start: higher as its cards grow (a bigger row still ends on the screen; the hero's text gives way) */
static Tween hkA; /* Home's size as drawn: it glides to the one set (0.35 s), never a jump */
static float home_ka(void) { return hkA.v > 0 ? hkA.v : home_k(); }
/* Home smaller is not one zoom: the posters shrink gently (a row gets a few more, never a flood of them) while the rows
   come closer and climb over the hero's text, so the screen holds more rows. Bigger stays one zoom. */
static float home_cardk(float k) { return k < 1 ? 1 - (1 - k) * 0.75f : k; }
/* Home's layout (a person's: homeStyle, see LY_*); a face without Edit Home shows Classic */
static int hsForce = -1; /* (the Home Studio demo drawing Home in another layout for a moment: homeedit_demo_draw) */
static int home_style(void) { static unsigned ser = ~0u; static int st; if (hsForce >= 0) return hsForce; if (!home_edit_available() || home_rows_only()) return 0; if (store_serial() != ser) { ser = store_serial(); st = atoi(store_get("homeStyle", "0")); if (st != LY_CINEMA && st != LY_UNFOLD) st = LY_CLASSIC; } /* (Billboard's 2, or anything unknown: Classic) */ return st; }
#define LAY_FLAT RGB(0x0e, 0x0f, 0x14) /* Unfold: the flat page under its rows (no backdrop) */
static float sstep(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }
static Tween hsA; static int hsShown = -1; /* the layout changing: the page dips out (hsA), changes layout (hsShown) and comes back */
static int style_shown(void) { return hsShown < 0 ? home_style() : hsShown; }
static int hs_ms(const Board *b) { return b->kind == 0 && style_shown() ? (style_shown() == LY_UNFOLD && !app_key_held() ? 140 : 220) : 150; } /* (Unfold: 140 after a single press, its words in as the unit settles; a held key as the others) */ /* the hero after a move: the layouts' words and art follow once the focus has rested 220 ms */
static float hs_k(void) { return hsA.v > 0 || hsShown >= 0 ? hsA.v : 1; }
static float rows_top(const Board *b) { if (b->kind != 0) return ROWS_TOP; float k = home_ka(), lift = k > 1 ? (k - 1) * (RC_H + 60 + 37) : 0; return ROWS_TOP - lift; } /* (Classic: never over 100%, its own top; bigger only for a moment, gliding down from another layout's size) */
static int band_on(void) { live_refresh(0); return live_catalogs() > 0; } /* (the live catalogs known first: the live row holds them, never rows of their own) */ /* (the live row holds the live catalogs: they are not rows of their own) */
/* every row Home can have, in the person's order: Continue Watching, Upcoming, Live TV, then each catalog; one not in
   the saved order (an addon installed since) goes just after the row it follows by default */
int board_home_slots(HomeSlot *out, int max) { static CatalogDef defs[MAXROWS]; int nd = sb_home_defs(defs, MAXROWS - 1); return home_slots(out, max, defs, nd, band_on()); } /* (the rule: core/homeslots.c, the same on every face) */
static Row *row_add(Board *b, const char *title, int wide, int label) {
  if (b->n >= MAXROWS) return NULL; Row *r = &b->rows[b->n++]; row_clear(r); memset(r, 0, sizeof *r); prep_free(r);
  snprintf(r->title, sizeof r->title, "%s", title); r->k = b->kind == 0 ? home_cardk(home_ka()) : 1; r->wide = wide; r->label = label; r->hidden = 1; r->closing = 0; r->hk = 1; r->popCol = -1; r->home = b->kind == 0; tween_set(&r->off, 0); tween_set(&r->a, 1); return r;
}
/* Unfold: the last place across a row (counted in cards from its first one in view) the unit can open at and stay whole
   inside the screen's margins (posters: 0..2; 16:9 cards: only the first) */
static int uf_slots(const Row *r) { float k = RK(r); int s = (int)((SB_W - 96 - UF_UW * k) / (((WIDE(r) ? UF_NW : UF_SW) + 20) * k) + 0.01f); return s < 0 ? 0 : s; } /* (counted in the focused row's own cards: the unit whole inside the margins) */
static void slide_row(Row *r) {
  if (r->grid) { tween_to(&r->off, 0, 0.18f, EASE_ROW); if (r->popCol != r->col) { r->popCol = r->col; focus_pop(&r->pop); } return; } /* (a grid line fits the screen: it never slides) */
  float w = step_of(r); int vis = (int)((SB_W - 96) / w), ly = LY(r);
  int k = r->col - (vis - 2); if (k < 0) k = 0; float off = k * w; if (r->col <= 0) off = 0;
  if (ly == LY_CINEMA) off = (r->col > 1 ? r->col - 1 : 0) * w; /* (Cinema: the row slides under a ring that keeps its column) */
  else if (ly == LY_UNFOLD) { int sm = uf_slots(r), lo = sm > 0, k0 = (int)(r->off.to / w + 0.5f); /* (Unfold: the focus moves, the row only when the unit nears an edge: a card kept in view before it and one after) */
    if (r->col - k0 > sm) k0 = r->col - sm; if (r->col - k0 < lo) k0 = r->col - lo; if (k0 < 0) k0 = 0; off = k0 * w; }
  tween_to(&r->off, off, ly == LY_UNFOLD ? UF_T_COL : ly ? 0.3f : 0.18f, ly == LY_UNFOLD ? UF_EASE(r->off.on || r->fc.on) : EASE_ROW);
  if (r->popCol != r->col) { r->popCol = r->col; focus_pop(&r->pop); } /* the floating copy pops on every move */
}
/* ---- Discover's filters: a type, a genre, a decade (the rows asked again with them; the decade sorts the answers) ---- */
static struct { char type[16], genre[48]; int cat, decade; /* the type, which of its catalogs, its genre (as the official Discover); decade: 0 (unused now) */
  int open, which, idx, n, top; float listW, roomMax, ow[200], ox[200], rx0, rroom, rfull, hx, hw, sxd; Tween wt[3]; double restAt; Tween sx; int hFrom, hTo; Tween hk, ha; char opt[200][96]; Tween a; float cx[4], cw[4], y; int nchip; } FL;
static int item_year(const Item *it) { for (const char *p = it->metaLine; *p; p++) if (p[0] >= '1' && p[0] <= '2' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '9' && p[3] >= '0' && p[3] <= '9') { int y = atoi(p); if (y >= 1890 && y <= 2100) return y; } return 0; }
static int year_ok(const Item *it) { if (!FL.decade) return 1; int y = item_year(it); if (!y) return 0; return FL.decade == 1 ? y < 1980 : y >= FL.decade && y < FL.decade + 10; }
static void year_keep(ItemList *l) { if (!FL.decade || !l) return; int k = 0; for (int i = 0; i < l->n; i++) if (year_ok(&l->items[i])) l->items[k++] = l->items[i]; l->n = k; }
/* a catalog answer finds its row through a packed token (board, row, generation): nothing to free */
static void *tok(Board *b, int row) { return (void *)(uintptr_t)(((uintptr_t)(b - boards) << 31) | ((uintptr_t)(b->gen & 0xffffff) << 7) | (uintptr_t)row); }
/* #116: a catalog row most of whose items the addon gives as landscape (posterShape) is drawn with 16:9 cards */
static void row_lcat(Row *r) { int ln = 0; for (int i = 0; i < r->items.n; i++) if (r->items.items[i].shape == 1) ln++; r->lcat = r->items.n > 0 && ln * 2 > r->items.n; }
static int first_visible_row(Board *b, int from, int dir);
static void on_catalog(ItemList *l, int cached, void *ud) {
  (void)cached; uintptr_t t = (uintptr_t)ud; Board *b = &boards[(t >> 31) & 1]; int row = t & 127; unsigned gen = (t >> 7) & 0xffffff;
  if ((b->gen & 0xffffff) != gen || row >= b->n) { itemlist_free(l); return; }
  int got = l->n; if (b->kind == 1) year_keep(l); /* (Discover's decade) */ taste_hide_list(l); /* (Not for me: out of every row) */
  { Row *r0 = &b->rows[row]; if (!got && l->total < 0 && r0->hasDef && r0->retries < 3) { static const double W[3] = { 8, 20, 45 }; r0->retryAt = app_now() + W[r0->retries]; r0->retries++; itemlist_free(l); /* no answer (an addon still making the list, busy, a blip): asked again in 8, 20 and 45 s before the row is left out */
      fprintf(stderr, "[home] %s: no answer, asked again in %.0f s\n", r0->title, W[r0->retries - 1]); return; } }
  Row *r = &b->rows[row]; row_clear(r); r->items = *l; free(l); r->locAt = 0; r->answered = 1;
  row_lcat(r);
  r->skipAt = got; r->skipAlt = r->items.total > got ? r->items.total : 0; r->more = r->hasDef && r->def.skip && r->items.n > 0; r->paging = 0; /* the next page from where the row stopped (16 kept of 100: asked from 100, titles 17-100 never showed), from the page's end if the addon only pages by its size */
  r->hidden = r->items.n == 0; if (r->col >= r->items.n) r->col = r->items.n ? r->items.n - 1 : 0;
  if (r->hidden && b->rowIdx == row) { int v = first_visible_row(b, row + 1, 1); if (v < 0) v = first_visible_row(b, row - 1, -1); if (v >= 0) b->rowIdx = v; } /* (the focused row came back empty, a list asked again in place: the focus never left on a hidden row) */
  if (cur() == b) { slide_row(r); b->heroPending = b->heroPending || (b->rowIdx == row); if (b->rowIdx == row && !b->heroPending) { b->heroAt = app_now(); b->heroPending = 1; } }
}
static int fits_below(Board *b, int vi, int i);
static void lay_shapes(Board *b);
static void lay_tick(Board *b, float dt);
static void uf_frost_tick(void); static void uf_frost_free(void);
/* the layouts' own motion (lay_tick): Cinema's shelf (the row shown, the one leaving, which way, since when); Unfold's
   page held by the row on the stage (where that row's top stands). snap: put there at once (entering Home, a layout just
   changed) */
static struct { int ciRow, ciFrom, ciDir; double ciAt; char ciKey[96]; int ufRow; Tween ufA; int snap; int ufCol, ufDir; double ufAt; } LS = { -1, -1, 1, 0, "", -1, { 0 }, 1, -1, 0, 0 }; /* ufCol / ufDir: the stage's column as last seen, and which way it last moved (0: its row just opened) */
static int filt_key(Board *b, int k);
static void filt_close(void);
static void filt_live(Board *b);
/* the rows as they were, found again by what they are (never by their place: a row appearing above, Upcoming episodes
   after a series is marked, would hand each row below the place of the one above it); on a library change
   (keepItems) a catalog row also keeps what it had loaded, its later pages and where it was in them */
typedef struct { char title[96], fid[SB_ID]; CatalogDef def; int hasDef; ItemList items; int col, skipAt, more; char (*ids)[SB_ID]; int nids; float off; Item *was; int nwas; } KeptRow; /* ids: a row without a catalog's titles in order (its cards glide to their new places) */ /* fid: the item focused in it */
static int ovNoTitle; /* Arrange rows draws a row small with its own name over it: the row's title left out */
static int keepItems, editAll; /* editAll: Arrange rows is open: every row made, the hidden ones too (dimmed: Row.dim) */
static int same_row(const KeptRow *k, const char *title, const CatalogDef *d, int hasDef) {
  if (strcmp(k->title, title) || k->hasDef != hasDef) return 0; if (!hasDef) return 1;
  return !strcmp(k->def.type, d->type) && !strcmp(k->def.url, d->url) && !strcmp(k->def.path, d->path) && !strcmp(k->def.extra, d->extra); }
/* a row of the library's (Continue Watching, Upcoming, Live TV) gone empty: it stays a moment, its last cards fading
   and shrinking where they stood, then closes as the rows under it move up */
static void row_ghosts(Row *r, const KeptRow *k, const ItemList *now) {
  if (!k || !k->was || !k->nwas) return; int n = 0; for (int q = 0; q < k->nwas && n < 8; q++) { int in = 0; for (int c = 0; now && c < now->n && !in; c++) in = !strcmp(now->items[c].id, k->was[q].id); if (!in) n++; }
  if (!n || !(r->gone = malloc(sizeof(Item) * (size_t)n))) return;
  for (int q = 0; q < k->nwas && r->ngone < n; q++) { int in = 0; for (int c = 0; now && c < now->n && !in; c++) in = !strcmp(now->items[c].id, k->was[q].id); if (!in) { r->gone[r->ngone] = k->was[q]; r->goneIdx[r->ngone] = (short)q; r->ngone++; } }
  r->goneAt = app_now(); r->goneOff = k->off;
}
static const KeptRow *kept_row(const KeptRow *kp, int nk, const char *title) { for (int j = 0; j < nk; j++) if (!kp[j].hasDef && !strcmp(kp[j].title, title)) return &kp[j]; return NULL; }
static void closing_row(Board *b, const KeptRow *kp, int nk, const char *title, int wide, int round) {
  const KeptRow *k = kept_row(kp, nk, title); if (!k || !k->nwas) return; Row *z = row_add(b, title, wide, 0); if (!z) return;
  z->hidden = 0; z->closing = 1; z->closeAt = app_now(); z->hk = 1; z->round = round; row_ghosts(z, k, NULL); }
static void board_special_row(Board *b, const KeptRow *kp, int nk, int which) {
  if (which == 0) { ItemList cw; if (lib_cw_items(&cw) > 0) { Row *r = row_add(b, "Continue Watching", 1, 0); if (r) { r->items = cw; r->hidden = 0; } else itemlist_clear(&cw); } else { itemlist_clear(&cw); closing_row(b, kp, nk, "Continue Watching", 1, 0); } }
  else if (which == 1) { ItemList up; if (notify_upcoming(&up) > 0) { Row *r = row_add(b, "Upcoming episodes", 1, 0); if (r) { r->items = up; r->hidden = 0; } else itemlist_clear(&up); } else closing_row(b, kp, nk, "Upcoming episodes", 1, 0); } /* the library's series airing in the next two weeks */
  else { ItemList lv; memset(&lv, 0, sizeof lv); /* (Discover never asks live_band: cleared below either way) */ if (b->kind == 0 && live_band(&lv) > 0) { Row *r = row_add(b, "Live TV", 0, 0); if (r) { r->items = lv; r->hidden = 0; r->round = 1; } else itemlist_clear(&lv); } else { itemlist_clear(&lv); if (b->kind == 0) closing_row(b, kp, nk, "Live TV", 0, 1); } } /* a live addon installed: All channels, the pinned, a few more */
}
/* ---- Discover's listing: the catalog chosen in the strip, asked with its genre, as lines of posters; its next page
   asked as the focus nears the end ---- */
static void hero_soon(Board *b, int ms);
/* Discover's listing: one catalog, or under the type "All" (FL.type "*") the same catalog of every type it has (an
   addon's "Popular" for films and for series), its members' titles taken in turn. Each member is paged on its own;
   the listing only grows at its end (a member's next titles wait until every member with more has answered) */
#define DMEM 4
static struct { CatalogDef def; ItemList all; int more, paging, skipAt; double pageAt; unsigned gen;
  CatalogDef m[DMEM]; int nm; ItemList part[DMEM]; int used[DMEM], has[DMEM], mMore[DMEM], mSkip[DMEM], mWait[DMEM]; double askAt; } DS;
static void disc_merge(void);
static void on_disc_page1(ItemList *l, int more, void *ud);
#define DUD(i) ((void *)(uintptr_t)(((DS.gen & 0x0fffffffu) << 4) | (unsigned)(i)))
static int dud_ok(void *ud, int *i) { unsigned u = (unsigned)(uintptr_t)ud; *i = (int)(u & 15); return (u >> 4) == (DS.gen & 0x0fffffffu) && *i < DS.nm; }

static int grid_n(void) { return grid_cols(); }
static void disc_grid(Board *b) {
  int f = 0; while (f < b->n && !b->rows[f].filt) f++; if (f >= b->n) return; int N = grid_n();
  int gi = b->rowIdx > f && b->rowIdx < b->n && b->rows[b->rowIdx].grid ? (b->rowIdx - f - 1) * N + b->rows[b->rowIdx].col : -1;
  static float oa[MAXROWS]; static int on[MAXROWS]; int old = b->n; for (int i = 0; i < old; i++) { oa[i] = b->rows[i].a.v; on[i] = b->rows[i].grid ? b->rows[i].items.n : 0; } /* (how each line showed: the next page adds lines, it does not redraw them) */
  for (int i = f + 1; i < b->n; i++) row_clear(&b->rows[i]); b->n = f + 1;
  for (int k = 0; k * N < DS.all.n && b->n < MAXROWS; k++) { Row *r = row_add(b, "", 0, 0); if (!r) break; int c = DS.all.n - k * N < N ? DS.all.n - k * N : N;
    r->grid = 1; r->hidden = 0; r->items.items = malloc(sizeof(Item) * (size_t)c); if (!r->items.items) { b->n--; break; } memcpy(r->items.items, DS.all.items + k * N, sizeof(Item) * (size_t)c); r->items.n = c; r->items.total = c; }
  if (gi >= 0) { int ri = f + 1 + gi / N; if (ri >= b->n) ri = b->n - 1; b->rowIdx = ri; if (b->rows[ri].grid) { int c = gi % N; b->rows[ri].col = c < b->rows[ri].items.n ? c : b->rows[ri].items.n - 1; } }
  for (int i = f + 1; i < b->n; i++) { Row *r = &b->rows[i]; slide_row(r); tween_set(&r->off, r->off.to);
    if (i < old && on[i]) { tween_set(&r->a, oa[i]); if (r->items.n > on[i]) { r->moveAt = app_now(); r->moveOff = 0; for (int c = 0; c < 48; c++) r->oldIdx[c] = (short)(c < on[i] ? c : -1); } } /* a line that was there stays as it was; posters added to it fade in */
    else tween_set(&r->a, 0); } /* a new line fades in as it comes into view, never a pop */
}
static void on_disc(ItemList *l, int cached, void *ud) {
  (void)cached; int mi; if (!dud_ok(ud, &mi)) { itemlist_free(l); return; } taste_hide_list(l);
  if (DS.nm == 1) { /* one catalog: its answer is the listing (its fresh answer replaces its kept one), as before */
    itemlist_clear(&DS.all); itemlist_clear(&DS.part[0]); DS.used[0] = 0; DS.all = *l; free(l); DS.has[0] = 1; DS.mSkip[0] = DS.all.total > DS.all.n ? DS.all.total : DS.all.n; DS.mMore[0] = DS.m[0].skip && DS.all.n > 0; DS.more = DS.mMore[0]; DS.paging = 0;
    Board *b = &boards[1]; disc_grid(b); if (cur() == b) hero_soon(b, 0); return; }
  if (DS.has[mi] && DS.used[mi]) { itemlist_free(l); return; } /* (several: a fresh answer after the kept one is used only if nothing of it shows yet) */
  itemlist_clear(&DS.part[mi]); DS.part[mi] = *l; free(l); DS.has[mi] = 1; DS.mSkip[mi] = DS.part[mi].total > DS.part[mi].n ? DS.part[mi].total : DS.part[mi].n; DS.mMore[mi] = DS.m[mi].skip && DS.part[mi].n > 0;
  disc_merge(); return;
}
static void on_disc_page(ItemList *l, int more, void *ud) {
  int mi; if (!dud_ok(ud, &mi)) { itemlist_free(l); return; } DS.mWait[mi] = 0;
  if (!l) { DS.mMore[mi] = 0; DS.pageAt = app_now() + 10; } /* (a page that failed: that member ends there) */
  else { ItemList *p = &DS.part[mi]; int got = l->n; taste_hide_list(l); /* (got: as the addon sent it, for its next page) */ Item *g = realloc(p->items, (size_t)(p->n + l->n + 1) * sizeof(Item));
    if (g) { p->items = g; memcpy(p->items + p->n, l->items, sizeof(Item) * (size_t)l->n); p->n += l->n; }
    DS.mSkip[mi] += got; if (!got || !more) DS.mMore[mi] = 0; itemlist_free(l); }
  int w = 0; for (int i = 0; i < DS.nm; i++) w |= DS.mWait[i]; if (!w) DS.paging = 0;
  disc_merge();
}
static void on_disc_page1(ItemList *l, int more, void *ud) { /* one catalog: its next page at the listing's end, as before */
  int mi; if (!dud_ok(ud, &mi)) { itemlist_free(l); return; } DS.paging = 0; if (!l) { DS.pageAt = app_now() + 10; return; } int got0 = l->n; taste_hide_list(l);
  int got = got0, add = 0; Item *g = realloc(DS.all.items, (size_t)(DS.all.n + l->n + 1) * sizeof(Item)); /* (got: as the addon sent it, for its next page) */
  if (g) { DS.all.items = g; for (int i = 0; i < l->n; i++) { int dup = 0; for (int k = 0; k < DS.all.n && !dup; k++) dup = !strcmp(DS.all.items[k].id, l->items[i].id); if (!dup && l->items[i].id[0]) { DS.all.items[DS.all.n++] = l->items[i]; add++; } } }
  itemlist_free(l); DS.mSkip[0] += got; if (!got || !add || !more || DS.all.n >= (MAXROWS - 2) * grid_n()) DS.more = 0;
  disc_grid(&boards[1]);
}
/* the members' titles into the listing, in turn, each once: only as far as every member that still has titles (or
   more to come) can give one, so nothing already shown moves */
static void disc_merge(void) {
  int add = 0;
  for (;;) { int any = 0, stall = 0;
    for (int i = 0; i < DS.nm; i++) { if (DS.used[i] < DS.part[i].n) any = 1; else if (DS.mMore[i] || !DS.has[i]) stall = 1; }
    if (!any || stall) break;
    for (int i = 0; i < DS.nm; i++) { if (DS.used[i] >= DS.part[i].n) continue; Item *it = &DS.part[i].items[DS.used[i]++]; if (!it->id[0]) continue;
      int dup = 0; for (int k = 0; k < DS.all.n && !dup; k++) dup = !strcmp(DS.all.items[k].id, it->id); if (dup) continue;
      Item *g = realloc(DS.all.items, (size_t)(DS.all.n + 1) * sizeof(Item)); if (!g) break; DS.all.items = g; DS.all.items[DS.all.n++] = *it; add++; } }
  int more = 0; for (int i = 0; i < DS.nm; i++) more |= DS.mMore[i]; DS.more = more && DS.all.n < (MAXROWS - 2) * grid_n();
  if (add || !DS.more) { Board *b = &boards[1]; int first = DS.all.n == add; disc_grid(b); if (first && cur() == b) hero_soon(b, 0); }
}
/* a member that never answers: the others are shown without it after 5 s (from the board's tick) */
static void disc_wait_tick(void) { if (!DS.nm || !DS.askAt || app_now() - DS.askAt < 5) return; int late = 0; for (int i = 0; i < DS.nm; i++) if (!DS.has[i]) { DS.has[i] = 1; DS.mMore[i] = 0; late = 1; } DS.askAt = 0; if (late) disc_merge(); }
static void grid_carry(Board *b, int from, int to) { if (from < 0 || to < 0 || from >= b->n || to >= b->n || !b->rows[from].grid || !b->rows[to].grid) return; Row *t = &b->rows[to]; int c = b->rows[from].col; t->col = c < t->items.n ? c : t->items.n - 1; } /* (the listing's lines: straight up and down, the column kept) */
static void disc_more(Board *b) { if (b->kind != 1 || !DS.more || DS.paging || app_now() < DS.pageAt || b->rowIdx < b->n - 3) return;
  if (DS.nm == 1) { DS.paging = 1; sb_catalog_page(&DS.m[0], DS.mSkip[0], on_disc_page1, DUD(0)); return; }
  int asked = 0; for (int i = 0; i < DS.nm; i++) if (DS.mMore[i] && DS.used[i] >= DS.part[i].n - grid_n()) { DS.mWait[i] = 1; asked = 1; sb_catalog_page(&DS.m[i], DS.mSkip[i], on_disc_page, DUD(i)); } /* (the members running low) */
  DS.paging = asked; }
/* Under All: every type's catalogs, one entry for the same catalog of one addon across types (its name and addon the
   same), its members the types that have it; in the order the types come (films, series, the rest) */
#define DGRP 48
typedef struct { CatalogDef m[DMEM]; char addon[64]; int nm; } DGroup;
static DGroup dgrp[DGRP]; static int ndgrp;
static int disc_groups(void) {
  static char ty[8][16]; int nt = sb_disc_types(ty, 8); ndgrp = 0;
  for (int t = 0; t < nt; t++) { static CatalogDef cs[64]; static char an[64][64]; int nc = sb_disc_cats(ty[t], cs, an, 64);
    for (int i = 0; i < nc; i++) { int g = 0; for (; g < ndgrp; g++) if (!strcmp(dgrp[g].m[0].title, cs[i].title) && !strcmp(dgrp[g].addon, an[i])) break;
      if (g == ndgrp) { if (ndgrp >= DGRP) continue; ndgrp++; dgrp[g].nm = 0; snprintf(dgrp[g].addon, sizeof dgrp[g].addon, "%s", an[i]); }
      if (dgrp[g].nm < DMEM) dgrp[g].m[dgrp[g].nm++] = cs[i]; } }
  return ndgrp; }
static int disc_all(void) { return !strcmp(FL.type, "*"); }
/* the catalog list the strip offers for its type: the type's own, or under All the groups (each by its first member) */
static int disc_cats(CatalogDef *cs, char (*an)[64], int max) {
  if (!disc_all()) return sb_disc_cats(FL.type, cs, an, max);
  int n = disc_groups(); if (n > max) n = max; for (int i = 0; i < n; i++) { cs[i] = dgrp[i].m[0]; if (an) snprintf(an[i], 64, "%s", dgrp[i].addon); } return n; }
/* a member's genres as one list: under All, the genres any member has (needed when any member needs one) */
static int disc_cat_genres(char (*out)[48], int max, int *req) {
  *req = 0; if (!disc_all()) { static CatalogDef cs[64]; int nc = sb_disc_cats(FL.type, cs, NULL, 64); if (!nc) return 0; return sb_disc_cat_genres(&cs[FL.cat < nc ? FL.cat : 0], out, max, req); }
  int ng = disc_groups(); if (!ng) return 0; DGroup *g = &dgrp[FL.cat < ng ? FL.cat : 0]; int n = 0;
  for (int k = 0; k < g->nm; k++) { static char gg[199][48]; int r = 0, m = sb_disc_cat_genres(&g->m[k], gg, 199, &r); if (r) *req = 1;
    for (int i = 0; i < m && n < max; i++) { int dup = 0; for (int j = 0; j < n && !dup; j++) dup = !strcmp(out[j], gg[i]); if (!dup) snprintf(out[n++], 48, "%s", gg[i]); } }
  return n; }
static int disc_catalog(void) { /* the strip's choice into the listing's members (as the official app starts: its first ones; with two types or more, All) */
  static char ty[8][16]; int nt = sb_disc_types(ty, 8); if (!nt) return 0; int okT = nt >= 2 && disc_all(); for (int i = 0; i < nt; i++) if (!strcmp(ty[i], FL.type)) okT = 1;
  if (!okT) { snprintf(FL.type, sizeof FL.type, "%s", nt >= 2 ? "*" : ty[0]); FL.cat = 0; FL.genre[0] = 0; }
  DS.nm = 0;
  if (!disc_all()) { static CatalogDef cs[64]; int nc = sb_disc_cats(FL.type, cs, NULL, 64); if (!nc) return 0; if (FL.cat >= nc) FL.cat = 0;
    DS.m[0] = cs[FL.cat]; if (FL.genre[0]) sb_disc_with_genre(&DS.m[0], FL.genre); DS.nm = 1; return 1; }
  int ng = disc_groups(); if (!ng) return 0; if (FL.cat >= ng) FL.cat = 0; DGroup *g = &dgrp[FL.cat];
  for (int k = 0; k < g->nm; k++) { CatalogDef d = g->m[k]; static char gg[199][48]; int req = 0, m = sb_disc_cat_genres(&d, gg, 199, &req);
    if (FL.genre[0]) { int has = 0; for (int i = 0; i < m && !has; i++) has = !strcmp(gg[i], FL.genre); if (!has) continue; sb_disc_with_genre(&d, FL.genre); } /* (a genre: the members that have it) */
    else if (req && m) sb_disc_with_genre(&d, gg[0]); /* (one that needs a genre: its first, as the official app) */
    DS.m[DS.nm++] = d; }
  return DS.nm > 0; }
static void load_catalog_rows(Board *b, int disc, int keep) {
  int oldRow = b->rowIdx; KeptRow *kp = NULL; int nk = 0, focK = -1;
  if (keep && b->n && (kp = calloc((size_t)b->n, sizeof *kp))) { nk = b->n; focK = b->rowIdx < b->n ? b->rowIdx : -1;
    for (int i = 0; i < nk; i++) { Row *r = &b->rows[i]; snprintf(kp[i].title, sizeof kp[i].title, "%s", r->title); kp[i].def = r->def; kp[i].hasDef = r->hasDef; kp[i].col = r->col; if (r->col >= 0 && r->col < r->items.n) snprintf(kp[i].fid, sizeof kp[i].fid, "%s", r->items.items[r->col].id);
      kp[i].off = r->off.v; if (!r->hasDef && r->items.n && (kp[i].ids = malloc(sizeof *kp[i].ids * (size_t)(r->items.n < 48 ? r->items.n : 48)))) { kp[i].nids = r->items.n < 48 ? r->items.n : 48; for (int c = 0; c < kp[i].nids; c++) snprintf(kp[i].ids[c], 64, "%s", r->items.items[c].id); if ((kp[i].was = malloc(sizeof(Item) * (size_t)kp[i].nids))) { memcpy(kp[i].was, r->items.items, sizeof(Item) * (size_t)kp[i].nids); kp[i].nwas = kp[i].nids; } } kp[i].skipAt = r->skipAt; kp[i].more = r->more;
      if (keepItems && r->hasDef && r->items.n) { kp[i].items = r->items; memset(&r->items, 0, sizeof r->items); } } }
  for (int i = 0; i < b->n; i++) row_clear(&b->rows[i]); b->n = 0; b->gen++;
  if (disc) { Row *f = row_add(b, "", 0, 0); if (f) { f->filt = 1; f->hidden = 0; } } /* Discover: the filter strip under the spotlight's dots */
  static CatalogDef defs[MAXROWS]; int nd = disc ? 0 : sb_home_defs(defs, MAXROWS - 1); /* (Discover: its listing, below) */
  if (disc) { DS.gen++; itemlist_clear(&DS.all); for (int i = 0; i < DMEM; i++) { itemlist_clear(&DS.part[i]); DS.used[i] = DS.has[i] = DS.mMore[i] = DS.mSkip[i] = DS.mWait[i] = 0; } DS.more = DS.paging = 0; DS.skipAt = 0; DS.pageAt = 0; DS.askAt = 0;
    if (disc_catalog()) { DS.askAt = app_now(); for (int i = 0; i < DS.nm; i++) sb_catalog_url(DS.m[i].url, DS.m[i].type, 100, on_disc, DUD(i)); fprintf(stderr, "[disc] %s %s (%d catalog%s)%s%s\n", FL.type, DS.m[0].title, DS.nm, DS.nm == 1 ? "" : "s", FL.genre[0] ? " · " : "", FL.genre); } } /* (one row kept for Continue Watching, or the strip) */
  /* Home: its rows in the person's order (core of Edit Home), a hidden one never made */
  static HomeSlot slots[MAXROWS + 3]; int ns = disc ? 0 : board_home_slots(slots, MAXROWS + 3);
  int all = editAll; /* (every row, the hidden ones too) */
  for (int si = 0; si < ns; si++) { if (slots[si].hidden && !all) continue;
    if (slots[si].kind == 4) { int n0 = b->n; ItemList fy; memset(&fy, 0, sizeof fy); /* For you (core/taste.h): the picks for the moment, as a row */
      if (taste_row(&fy, 20) > 0) { Row *r = row_add(b, "For you", 0, 0); if (r) { r->items = fy; r->hidden = 0; } else itemlist_clear(&fy); } else { itemlist_clear(&fy); if (all) { Row *e = row_add(b, "For you", 0, 0); if (e) e->hidden = 0; } }
      if (b->n > n0) { Row *e = &b->rows[b->n - 1]; snprintf(e->key, sizeof e->key, "%s", slots[si].key); e->dim = slots[si].hidden != 0; } continue; }
    if (slots[si].kind < 3) { int n0 = b->n; board_special_row(b, kp, nk, slots[si].kind);
      if (b->n == n0 && all) { Row *e = row_add(b, slots[si].title, slots[si].kind < 2, 0); if (e) { e->round = slots[si].kind == 2; e->hidden = 0; } } /* (editing: an empty one still has its place to move) */
      if (b->n > n0) { Row *e = &b->rows[b->n - 1]; snprintf(e->key, sizeof e->key, "%s", slots[si].key); e->dim = slots[si].hidden != 0; } continue; }
    int d = slots[si].d; if (d < 0 || d >= nd) continue;
    Row *r = row_add(b, defs[d].title, 0, 0); if (!r) break; int ri = (int)(r - b->rows); r->def = defs[d]; r->hasDef = 1; snprintf(r->key, sizeof r->key, "%s", slots[si].key); r->dim = slots[si].hidden != 0;
    int k = -1; for (int j = 0; j < nk && k < 0; j++) if (same_row(&kp[j], r->title, &r->def, 1)) k = j;
    if (k >= 0) { r->col = kp[k].col; if (kp[k].items.n) { r->answered = 1; r->items = kp[k].items; memset(&kp[k].items, 0, sizeof kp[k].items); row_lcat(r); r->skipAt = kp[k].skipAt; r->more = kp[k].more; r->hidden = 0; continue; } } /* (what it had, kept: not asked again) */
    sb_catalog(&defs[d], on_catalog, tok(b, ri)); }
  if (keep) for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; if (r->hasDef || r->closing || r->filt || r->grid) continue; int found = 0;
    for (int j = 0; j < nk && !found; j++) if (same_row(&kp[j], r->title, &r->def, 0)) found = 1;
    if (!found && nk && r->title[0]) { r->opening = 1; r->openAt = app_now(); r->hk = 0; tween_set(&r->a, 0); for (int c = 0; c < r->items.n && c < 48; c++) r->oldIdx[c] = -1; r->moveAt = app_now(); r->moveOff = 0; continue; } /* a row just come (Upcoming after a mark): it opens, its cards fading in */
    for (int j = 0; j < nk; j++) if (same_row(&kp[j], r->title, &r->def, 0)) { r->col = kp[j].col; row_ghosts(r, &kp[j], &r->items);
    for (int c = 0; c < r->items.n && kp[j].fid[0]; c++) if (!strcmp(r->items.items[c].id, kp[j].fid)) { r->col = c; break; }
    int moved = 0; for (int c = 0; c < r->items.n && c < 48; c++) { int o = -1; for (int q = 0; q < kp[j].nids && o < 0; q++) if (!strcmp(kp[j].ids[q], r->items.items[c].id)) o = q; r->oldIdx[c] = (short)o; if (o != c) moved = 1; }
    if ((moved || r->ngone || r->items.n != kp[j].nids) && kp[j].nids) { r->moveAt = app_now(); r->moveOff = kp[j].off; } break; } } /* (and the very title focused, wherever it moved: a channel just played goes first in Live TV; the cards glide there) */ /* (and the very title focused, wherever it moved: a channel just played goes first in Live TV) */ /* (Continue Watching, Upcoming, Live TV: by their names) */
  int focNew = -1; if (focK >= 0) for (int i = 0; i < b->n && focNew < 0; i++) if (same_row(&kp[focK], b->rows[i].title, &b->rows[i].def, b->rows[i].hasDef)) focNew = i;
  for (int j = 0; j < nk; j++) { itemlist_clear(&kp[j].items); free(kp[j].ids); free(kp[j].was); } free(kp);
  if (keep) for (int i = 0; i < b->n; i++) { slide_row(&b->rows[i]); tween_set(&b->rows[i].off, b->rows[i].off.to); } /* each row shown where it was, not slid back from its start */
  if (keep) { b->rowIdx = focNew >= 0 ? focNew : oldRow < b->n ? oldRow : (b->n ? b->n - 1 : 0); /* the same row as before, wherever it is now */ if (b->rowIdx < b->n && b->rows[b->rowIdx].closing) { int nx = first_visible_row(b, b->rowIdx + 1, 1); if (nx >= 0) b->rowIdx = nx; } /* (never on the row closing) */ for (int j = 0; j < b->n; j++) { Row *r = &b->rows[j]; if (r->items.n && r->col >= r->items.n) r->col = r->items.n - 1; } }
  else b->rowIdx = 0;
}
/* ---- the spotlight's own picks: this year's new films and the trending series, alternating (not the first row again) ---- */
static void hero_soon(Board *b, int ms);
static void logos_ahead(Board *b, int force);
static int feat_keep(const Item *it) { return it->id[0] && (it->background[0] || it->poster[0]); }
static void feat_done(Board *b) {
  if (!b->featGotM || !b->featGotS || b->nfeat) return; /* both lists in, once (a cached list answers again when refreshed) */
  int mv[4], sr[64], nm = 0, ns = 0;
  for (int i = 0; i < b->featM.n && nm < 4; i++) if (feat_keep(&b->featM.items[i])) mv[nm++] = i;
  for (int i = 0; i < b->featS.n && ns < 64; i++) if (feat_keep(&b->featS.items[i])) sr[ns++] = i;
  int srr[64], k = 0; for (int i = 4; i < ns; i++) srr[k++] = sr[i]; for (int i = 0; i < 4 && i < ns; i++) srr[k++] = sr[i]; /* a little further down the trending list than the row below */
  for (int i = 0; i < 4; i++) { if (i < nm && b->nfeat < NFEAT) b->feat[b->nfeat++] = b->featM.items[mv[i]]; if (i < k && b->nfeat < NFEAT) b->feat[b->nfeat++] = b->featS.items[srr[i]]; }
  itemlist_clear(&b->featM); itemlist_clear(&b->featS);
  if (!b->nfeat) { b->featLoad = 0; return; }
  b->featIdx = 0; for (int i = 0; i < NFEAT; i++) tween_set(&b->dotW[i], i == 0 ? 34 : 10);
  logos_ahead(b, 1); /* the spotlight's text art, all of it, now: it shows each title's art the moment it comes round */
  if (b->featOn && cur() == b) hero_soon(b, 0);
}
static void on_feat(ItemList *l, int cached, void *ud) {
  (void)cached; Board *b = &boards[1]; int series = (int)(uintptr_t)ud;
  if (b->nfeat || (series ? b->featGotS : b->featGotM)) { itemlist_free(l); return; } taste_hide_list(l);
  if (series) { b->featS = *l; b->featGotS = 1; } else { b->featM = *l; b->featGotM = 1; } free(l);
  feat_done(b);
}
/* ---- For you (core/taste.h): once this profile has picks, the top of Discover is a calm shelf of their posters (the
   trending spotlight until then). The owner's design (2026-11-24):
   - the moments always out, one line of pills over the shelf, with one highlight only: the moment in use. Landing on a
     pill takes that moment (taste_pick_moment, then taste_row): the whole shelf changes and the focus goes back to its
     first pick. No "For you" word and no sentence;
   - one row of posters on a glass shelf, all the same size; the focused one lifts a little with its name under it;
   - at rest on a poster it unfolds sideways into a wide card (its neighbours slide over): its art, name or logo, facts
     and description, which stay showing while its trailer plays inside it (the trailer setting and volume, on every TV:
     the owner's weak TV plays them fine). Any key folds it back;
   - More like this (the card menu) puts one title's nearest titles on the shelf; one lit pill names it, Back steps back.
   While the shelf shows, the strip and the grid sit FY_PUSH lower; in the grid it gives way to the selected poster's face.
   Kept in this one place: another look for For you replaces only these functions ---- */
#define FY_TRAIL 4
#define FY_CW UF_SW         /* every poster: Unfold's (the same pictures, 240x360) */
#define FY_CH UF_SH
#define FY_GAP 20.0f
#define FY_PILL_Y TREND_Y
#define FY_PILL_H 56.0f   /* the moments: the app's own pills (the strip's), centred */
#define FY_TOP (TREND_Y + 84)
#define FY_PUSH 102.0f      /* how much lower the strip and the grid sit while the shelf shows */
#define FY_X0 48.0f        /* the shelf's first poster, from the start edge (Unfold's) */
#define FY_UW UF_UW        /* a poster unfolded: Unfold's unit, 1180 wide */
static uint32_t acc_light(void);
static float hl_over(float hx, float hw, float x, float w);
static int logo_fit(const char *u, float maxW, float maxH, float *w, float *h, GLuint *t);
static const MetaParts *pic_meta(const Item *it, int px);
static const char *desc_fit_w(const char *d, float w, int maxL, int px, int wt, int *nl);
/* (Unfold's own pieces: the shelf's unit is drawn as Unfold's is) */
static uint32_t uf_panel(Board *b); static GLuint uf_frost(const char *url, int w, int h, float *a); static GLuint uf_frost_peek(const char *url, float *a);
static void uf_frost_draw(GLuint ft, float ax, float aw, float ux, float uw, float cy, float uh, float R, float fw, float a, int rtl);
static void uf_melt(float ax, float aw, float cy, float uh, float fw, float gap, float R, uint32_t pc, int rtl); static int uf_land(const Item *it, char *bu, size_t cap);
static GLuint uf_pic(const char *url, int w, int h, float *asp, float *k); static int uf_blur_fill(const char *pu, int card, float x, float y, float w, float h, float R, float dim, float a);
static void art_cover(GLuint t, float asp, float x, float y, float w, float h, float r, float slide, uint32_t tint); static float ufPwF;
static float head_draw(Board *b, float x, float bot, float maxW, float maxH, int px, int n, float a); static float head_h(Board *b, float maxW, float maxH, int px);
static float facts_draw(Board *b, const MetaParts *mp, float x, float y, int px, uint32_t c, float maxW, int ep); static HeroLay *hero_lay(Board *b);
static int play_pill(Board *b); static float play_h(int px); static float play_line(Board *b, const Item *it, float x, float y, int px, float a, int al);
static struct { int on, focus, idx, n, pend, ptr, inKind, inDir, hSet; unsigned ver, gen; TasteMoment M; int ch[8]; float cw[8], cx[8];
  Tween up, pos, pk, uk, ok, hx, hw, sk, ma; int prev, more, mn, mi, mc[TMD_N]; float mw[TMD_N], mx[TMD_N], mGen; double inAt; Nudge nd; char trailLab[128]; unsigned trailGen;
  int trail; char tname[FY_TRAIL][96]; Item saved[FY_TRAIL][NFEAT]; int nsaved[FY_TRAIL], idxSaved[FY_TRAIL]; int mLive; double mAt; } FY; /* (mLive: the More choice whose posters show (n + 1), mAt: when the focus last moved in it) */
/* (focus: on the pills, idx the pill; ptr: a poster pointed at; pos: the shelf's scroll, in places; up: the shelf showing;
   pk: the pills showing; uk: the focused poster opened into its unit (at once, as Unfold's); ok: the one the focus left,
   folding (prev) while the next opens: the unit seen gliding from one to the next; sk: the lit pill's scale while the pills have the focus; hx/hw: the lit pill's glass, sliding from one moment to the next;
   inDir: the side a new shelf comes in from) */
static void feat_arm(Board *b);
static int fy_car(const Board *b) { return b->kind == 1 && (FY.on || FY.trail) && b->nfeat > 0; } /* the shelf is Discover's top (else the trending spotlight) */
static int fy_pill_on(void) { return SB_TASTE_ROW && FY.on && !FY.trail; }
static float fy_push(void) { return FY_PUSH * FY.up.to; }
static void fy_in(int kind) { FY.inAt = app_now(); FY.inKind = kind; if (!kind) FY.inDir = 0; tween_set(&FY.uk, 0); tween_set(&FY.ok, 0); FY.prev = -1; } /* the posters come in one after another: 0 rising (Discover opens), 1 other titles */
static float fy_first(int n, int idx) { (void)n; return idx > 1 ? (float)(idx - 1) : 0; } /* the scroll (in places): the focused poster at the first or second place, as Unfold's unit (room for it to open) */
static void fy_snap(Board *b) { FY.ptr = 0; tween_set(&FY.pos, fy_first(b->nfeat, b->featIdx)); }
static int fy_put(Board *b, const Item *src, int n) { /* titles into the line, each once; how many */
  int k = 0; for (int i = 0; i < n && k < NFEAT; i++) { if (!src[i].id[0]) continue; int dup = 0; for (int j = 0; j < k && !dup; j++) dup = !strcmp(b->feat[j].id, src[i].id); if (!dup) b->feat[k++] = src[i]; } return k; }
static int fy_chosen(void) { for (int i = 0; i < FY.n; i++) if (FY.ch[i] == FY.M.chosen) return i; return -1; }
static void fy_chips(void) { /* the moments to offer: kept in the order they stand in while they are the same ones (a pill never jumps when it is taken) */
  int n = FY.M.nchips < 0 ? 0 : FY.M.nchips > 8 ? 8 : FY.M.nchips, same = n == FY.n, at = FY.idx >= 0 && FY.idx < FY.n ? FY.ch[FY.idx] : -99;
  for (int i = 0; same && i < n; i++) { int f = 0; for (int j = 0; j < FY.n; j++) if (FY.ch[j] == FY.M.chips[i]) f = 1; same = f; }
  if (!same) { for (int i = 0; i < n; i++) FY.ch[i] = FY.M.chips[i]; FY.n = n; FY.gen = 0; FY.idx = 0; for (int i = 0; i < n; i++) if (FY.ch[i] == at) FY.idx = i; }
  if (FY.idx >= FY.n) FY.idx = FY.n ? FY.n - 1 : 0; if (FY.idx < 0) FY.idx = 0; if (!FY.n) FY.focus = 0; }
static int fy_fill(Board *b) { /* For you's picks into the line; 0: none (nothing touched) */
  if (!SB_TASTE_ROW || b->kind != 1 || FY.trail) return 0; ItemList r; int n = taste_row(&r, NFEAT); if (n <= 0 || !r.items || r.n <= 0) { itemlist_clear(&r); return 0; }
  int any = 0; for (int i = 0; i < r.n; i++) if (r.items[i].id[0]) { any = 1; break; } if (!any) { itemlist_clear(&r); return 0; }
  b->nfeat = fy_put(b, r.items, r.n); itemlist_clear(&r); taste_moment(&FY.M); fy_chips(); FY.ver = taste_version(); FY.on = 1;
  for (int i = 0; i < b->nfeat && i < 5; i++) taste_row_shown(&b->feat[i], i);
  b->featIdx = 0; b->featLoad = 0; fy_snap(b); return 1; }
static void fy_refresh(Board *b) { /* new picks or another moment: the line's titles again; the focus stays on its title when it is still there, else at its place */
  static char old[NFEAT][SB_ID]; int was = b->nfeat, wi = was ? b->featIdx % was : 0; for (int i = 0; i < was; i++) snprintf(old[i], SB_ID, "%s", b->feat[i].id);
  FY.ver = taste_version(); if (!fy_fill(b)) return; /* (none now: it stays as it is) */
  int n = b->nfeat, at = -1, diff = n != was; for (int i = 0; i < n; i++) { if (was && !strcmp(b->feat[i].id, old[wi])) at = i; if (i < was && strcmp(b->feat[i].id, old[i])) diff = 1; }
  b->featIdx = at >= 0 ? at : wi < n ? wi : n - 1; fy_snap(b); if (diff) fy_in(1); if (cur() == b) hero_soon(b, 0); }
static void fy_sim_cb(ItemList *l, void *ud) { /* More like this answered: a step on the trail (nothing found: it stays as it is) */
  Board *b = &boards[1]; (void)ud; FY.pend = 0; if (!l) { app_card_shake(); return; }
  int any = 0; for (int i = 0; i < l->n; i++) if (l->items[i].id[0]) { any = 1; break; }
  if (!any || FY.trail >= FY_TRAIL) { itemlist_free(l); if (!any) app_card_shake(); return; }
  int t = FY.trail; memcpy(FY.saved[t], b->feat, sizeof(Item) * (size_t)b->nfeat); FY.nsaved[t] = b->nfeat; FY.idxSaved[t] = b->featIdx; FY.trail++;
  b->nfeat = fy_put(b, l->items, l->n); itemlist_free(l);
  b->featIdx = 0; b->featOn = 1; FY.focus = 0; fy_snap(b); fy_in(1); hero_soon(b, 0); feat_arm(b); }
void board_more_like(const Item *it) { /* a poster in Discover: the line becomes that title's nearest titles */
  Board *b = &boards[1]; if (!SB_TASTE_MORE || !it || b->kind != 1 || FY.pend || FY.trail >= FY_TRAIL) return; FY.pend = 1; int t = FY.trail; snprintf(FY.tname[t], sizeof FY.tname[t], "%s", it->name); sound_focus(); taste_similar(it->type, it->id, fy_sim_cb, NULL); }
static int fy_back(Board *b) { if (!FY.trail) return 0; int t = --FY.trail, n = FY.nsaved[t] < 0 ? 0 : FY.nsaved[t] > NFEAT ? NFEAT : FY.nsaved[t]; memcpy(b->feat, FY.saved[t], sizeof(Item) * (size_t)n); b->nfeat = n; b->featIdx = n && FY.idxSaved[t] >= 0 && FY.idxSaved[t] < n ? FY.idxSaved[t] : 0;
  fy_snap(b); fy_in(1); hero_soon(b, 0); feat_arm(b); sound_focus(); return 1; }
/* a pill landed on: that moment for the whole shelf, the focus on its first pick (-1: the app's own choice again) */
static void fy_take(Board *b, int i) { if (i < 0 || i >= FY.n) return; int m = FY.ch[i]; if (m == FY.M.chosen || m == TMD_MORE) { FY.idx = i; return; } /* (More: landed on, it waits for OK to open) */
  FY.inDir = i > FY.idx ? 1 : -1; taste_pick_moment(m == FY.M.moment ? -1 : m); sound_play(SND_TOGGLE); fy_refresh(b); taste_moment(&FY.M); fy_chips(); FY.idx = fy_chosen() >= 0 ? fy_chosen() : i; b->featIdx = 0; fy_snap(b); fy_in(1); }
/* More: the line becomes More and the other moods its picks can fill (the strip's way: an open pill's choices in its
   line); OK takes one (it stays in the line for the visit: Taste), Back or Up closes, Down closes and goes to the posters */
static void fy_more_open(void) { FY.mn = taste_moods_more(FY.mc, TMD_N); if (FY.mn <= 0) { nudge_start(&FY.nd, K_RIGHT); return; } FY.more = 1; FY.mi = 0; FY.mGen = -1; FY.mLive = 0; FY.mAt = app_now(); tween_to(&FY.ma, 1, GLIDE_DUR, GLIDE_EASE); sound_play(SND_TOGGLE); }
static void fy_more_close(void) { if (!FY.more) return; FY.more = 0; tween_to(&FY.ma, 0, GLIDE_DUR, GLIDE_EASE); }
static void fy_more_pick(Board *b, int i) { if (i < 0 || i >= FY.mn) return; int m = FY.mc[i]; fy_more_close(); FY.inDir = 1; taste_pick_moment(m); sound_play(SND_TOGGLE); fy_refresh(b); taste_moment(&FY.M); fy_chips(); FY.idx = fy_chosen() >= 0 ? fy_chosen() : FY.idx; b->featIdx = 0; fy_snap(b); fy_in(1); }
/* the focus to another poster: the unit it had folds while the new one opens, one clock (Unfold's) */
static void fy_move(Board *b, int to) { int fr = b->featIdx; if (to == fr) return; FY.prev = fr; tween_set(&FY.ok, FY.uk.v); tween_to(&FY.ok, 0, UF_T_COL, EASE_EMPH); tween_set(&FY.uk, 0); b->featIdx = to; }
/* the keys of the shelf and its pills: 1 when the key was theirs (Down, OK on a poster and Up past the pills are the spotlight's own) */
static int fy_key(Board *b, int k) {
  if (!fy_car(b)) { FY.focus = 0; return 0; } FY.ptr = 0;
  int n = b->nfeat; if (b->featIdx >= n || b->featIdx < 0) b->featIdx = 0;
  if (FY.focus && (!fy_pill_on() || !FY.n)) FY.focus = 0;
  if (FY.focus && FY.more) {
    if (k == K_LEFT || k == K_RIGHT) { int d = k == K_RIGHT ? 1 : -1; if (FY.mi + d >= 0 && FY.mi + d < FY.mn) { FY.mi += d; FY.mAt = app_now(); sound_focus(); } else nudge_start(&FY.nd, k); return 1; }
    if (k == K_OK) { fy_more_pick(b, FY.mi); return 1; }
    if (k == K_DOWN) { fy_more_close(); FY.focus = 0; sound_focus(); return 1; }
    fy_more_close(); sound_focus(); return 1; } /* (Back, Up: closed, the focus on More) */
  if (FY.focus) {
    if (k == K_LEFT || k == K_RIGHT) { int d = k == K_RIGHT ? 1 : -1; if (FY.idx + d >= 0 && FY.idx + d < FY.n) { if (FY.ch[FY.idx + d] == TMD_MORE) { FY.idx += d; sound_focus(); } else fy_take(b, FY.idx + d); } else nudge_start(&FY.nd, k); return 1; } /* (Right is onward in every language: the keys come mirrored already) */
    if (k == K_OK) { if (FY.idx >= 0 && FY.idx < FY.n && FY.ch[FY.idx] == TMD_MORE) fy_more_open(); return 1; } /* (a mood: landing took it already) */
    if (k == K_DOWN || k == K_BACK) { FY.focus = 0; sound_focus(); return 1; }
    if (k == K_UP) { FY.focus = 0; topnav_focus(); return 1; }
    return 1; }
  if (k == K_LEFT || k == K_RIGHT) { int d = k == K_RIGHT ? 1 : -1;
    if (b->featIdx + d >= 0 && b->featIdx + d < n) fy_move(b, b->featIdx + d); else { nudge_start(&FY.nd, k); return 1; }
    b->swDir = d; hero_soon(b, hs_ms(b)); feat_arm(b); sound_focus(); return 1; }
  if (k == K_UP && fy_pill_on() && FY.n) { int c = fy_chosen(); FY.focus = 1; FY.idx = c >= 0 ? c : 0; sound_focus(); return 1; }
  return 0; }
/* the pointer: a poster pointed at takes the focus where it stands (a click opens it); a pill pointed at is landed on */
static void fy_card_ptr(int a, int i) { Board *b = cur(); (void)a; if (!b || b->kind != 1 || i < 0 || i >= b->nfeat) return; int was = topNav.active; topNav.active = 0; FY.focus = 0; if (!was && b->featOn && b->featIdx == i) return;
  b->featOn = 1; fy_move(b, i); FY.ptr = 1; hero_soon(b, hs_ms(b)); feat_arm(b); }
static void fy_pill_ptr(int a, int i) { Board *b = cur(); (void)a; if (!b || b->kind != 1 || i < 0 || i >= FY.n || !fy_pill_on() || !fy_car(b)) return; topNav.active = 0; if (!b->featOn) { b->featOn = 1; hero_soon(b, hs_ms(b)); } FY.focus = 1; if (FY.ch[i] == TMD_MORE) { FY.idx = i; return; } /* (More pointed at: focused; the click's OK opens it) */ fy_more_close(); fy_take(b, i); }
static void fy_more_ptr(int a, int i) { Board *b = cur(); (void)a; if (!b || b->kind != 1 || !FY.more || i < 0 || i >= FY.mn) return; topNav.active = 0; FY.focus = 1; FY.mi = i; } /* (pointed at: focused; the click's OK takes it) */
static void fy_words(void) { /* the pills' widths (and the trail's one), measured when they change, not every frame */
  if (FY.gen != i18n_gen() + 1) { FY.gen = i18n_gen() + 1; for (int i = 0; i < FY.n; i++) FY.cw[i] = 26 + 26 + 10 + text_width(taste_moment_name(FY.ch[i]), 24, 700, 0) + 26; FY.trailGen = 0; }
  if (FY.trail && FY.trailGen != (unsigned)FY.trail + 100u * i18n_gen()) { FY.trailGen = (unsigned)FY.trail + 100u * i18n_gen(); snprintf(FY.trailLab, sizeof FY.trailLab, "%s", FY.tname[(FY.trail > FY_TRAIL ? FY_TRAIL : FY.trail) - 1]); } }
/* where the focused poster stands (mirrored), for the trailer's card and the drawing */
static float fy_ow(const Board *b, int i) { return i == b->featIdx ? FY.uk.v : i == FY.prev ? FY.ok.v : 0; } /* how far a poster is opened */
static float fy_w(const Board *b, int i) { return FY_CW + (FY_UW - FY_CW) * fy_ow(b, i); }
static float fy_x(const Board *b, int i) { float x = FY_X0 + (i - FY.pos.v) * (FY_CW + FY_GAP); if (i > b->featIdx) x += (FY_UW - FY_CW) * FY.uk.v; if (FY.prev >= 0 && FY.prev != b->featIdx && i > FY.prev) x += (FY_UW - FY_CW) * FY.ok.v; return app_rtl() ? SB_W - x - fy_w(b, i) : x; }
int board_shelf_card(void) { Board *b = cur(); return b && b->kind == 1 && fy_car(b) && spotOn(b) && !FY.focus && !topNav.active; } /* the trailer plays in the unfolded poster (whatever the trailer's place on Home) */
static int fy_trailer_rect(Board *b, float *x, float *y, float *w, float *h) { if (!board_shelf_card() || FY.uk.v < 0.98f || b->featIdx >= b->nfeat) return 0;
  float ux = fy_x(b, b->featIdx); *w = UF_AW; *h = FY_CH; *y = FY_TOP; *x = app_rtl() ? ux + FY_UW - UF_AW : ux; return 1; } /* (the unit's art, exactly, as Unfold's) */
/* the unfolded poster: Unfold's unit, the same one (uf_unit): the title's backdrop on the leading side melting into its
   own frost, and on the glass the line over its name, its logo (or name), facts, description and, with Play from Home,
   its Play pill; the trailer plays in the art only (the words beside it stay). u: how far it has opened */
static void fy_unit(Board *b, const Item *it, float ux, float cy, float uw, float u, int active) {
  const float uh = FY_CH; float pa = sstep(0, 0.35f, u); if (pa <= 0.003f) return; int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  float R = CARD_R + (24 - CARD_R) * u, aw = UF_AW; if (aw > uw) aw = uw; float ax = rtl ? ux + uw - aw : ux;
  float gap = uw - aw, gr = gap < R ? (gap > 0 ? gap : 0) : R, ex = rtl ? ax - gr : ax, ew = aw + gr, fw = 240 * sstep(0, 1, gap / 540); if (fw > aw * 0.5f) fw = aw * 0.5f;
  gfx_opacity_push(pa); uint32_t pc = uf_panel(b); gfx_rrect(ux, cy, uw, uh, R, pc);
  char bu[512] = "", pu[512]; int landp = uf_land(it, bu, sizeof bu); sb_poster_of(it, pu, sizeof pu); float asp = 0, k = 0; GLuint t = landp ? uf_pic(bu, 1280, 720, &asp, &k) : 0;
  gfx_clip_push(ax, cy, aw, uh);
  if (!(t && k >= 1)) uf_blur_fill(pu, 1, ex, cy, ew, uh, R, 0.55f, 1); /* (its backdrop on its way: its poster's blur, never the poster stretched) */
  if (t && k > 0 && asp > 0) art_cover(t, asp, ex, cy, ew, uh, R, 0.5f, WHITE_A((int)(255 * k)));
  gfx_clip_pop();
  float tk = btr_card_any() > 0.001f && !strcmp(btr_card_title(), it->id) ? btr_card_any() : 0;
  if (tk > 0) { gfx_clip_push(ax, cy, aw, uh); gfx_hole(ex, cy, ew, uh, R, tk); gfx_clip_pop(); } /* the trailer: in the art, exactly */
  ufPwF = FY_UW - aw; { float fa = 0, fp = 0; GLuint tn = landp ? uf_frost(bu, 1280, 720, &fa) : uf_frost(pu, (int)UF_SW, (int)UF_SH, &fa), tp = landp && fa < 1 ? uf_frost_peek(pu, &fp) : 0;
    if (!((tn && fa >= 1) || (tp && fp >= 1))) uf_melt(ax, aw, cy, uh, fw, gap, R, pc, rtl);
    if (tp && fp > 0.003f) uf_frost_draw(tp, ax, aw, ux, uw, cy, uh, R, fw, fp, rtl);
    uf_frost_draw(tn, ax, aw, ux, uw, cy, uh, R, fw, fa, rtl); }
  if (tk > 0 && btr_playing()) board_playing_mark(ax, cy, uh, tk);
  { float mx = 16 + (tk > 0 && btr_playing() ? 68 * tk : 0); card_marks(it, rtl ? ax + aw - mx - 42 : ax + mx, cy + 16, rtl ? -1 : 1); }
  gfx_rrect_v(ux, cy, uw, uh * 0.5f, R, WHITE_A(10), WHITE_A(0)); /* (a little light from above, over picture and glass alike) */
  /* the words, once the hero has this title (they fade in with it), in the glass from x 676 */
  if (b->heroSet && !strcmp(b->view.id, it->id) && u > 0.6f) { HeroLay *hl = hero_lay(b); float ha = b->heroA.v * sstep(0.6f, 1, u) * sstep(1140, 1178, uw), tx = rtl ? ux + uw - 676 : ux + 676;
    if (ha > 0.003f) { gfx_clip_push(ux, cy, uw, uh); gfx_opacity_push(ha);
      float kb = 126 - head_h(b, 470, 80, 52) - 12; if (kb > 56) kb = 56; if (b->kickU[0]) text_draw(b->kickU, tx, cy + kb - BL(22), 22, 700, WHITE_A(190), 2.0f, 470, al);
      head_draw(b, tx, cy + 126, 470, 80, 52, 1, 1);
      (void)hl; meta_draw_p(pic_meta(it, 24), tx, cy + 174 - BL(24), WHITE_A(225), al); /* (its facts, as the card's: Discover keeps no hero facts of its own) */
      int pl = play_pill(b); float pTop = 360 - 20 - play_h(24), dTop = 194 - 4, room = (pl ? pTop - 6 : 344) - dTop;
      if (b->view.desc[0]) { /* whole: 22 px, then 20, 18, 17; then the whole sentences that fit; never "…" (none rather than cut) */
        static const int PX[4] = { 22, 20, 18, 17 }, LH[4] = { 28, 25, 23, 21 }; const char *dd = NULL; int dn = 0, ds = 0;
        for (int q = 0; q < 4 && !dd; q++) { int ml = (int)(room / LH[q]), n2; if (ml < 1) continue; if (ml > 5) ml = 5; const char *d = desc_fit_w(b->view.desc, 470, ml, PX[q], 400, &n2); if (!strcmp(d, b->view.desc)) { dd = d; dn = n2; ds = q; } }
        for (int q = 0; q < 4 && !dd; q++) { int ml = (int)(room / LH[q]), n2; if (ml < 1) continue; if (ml > 5) ml = 5; const char *d = desc_fit_w(b->view.desc, 470, ml, PX[q], 400, &n2); size_t l = strlen(d); if (n2 > 0 && !(l >= 3 && !memcmp(d + l - 3, "\xe2\x80\xa6", 3))) { dd = d; dn = n2; ds = q; } }
        if (dd) text_draw_wrapped(dd, tx, cy + dTop, 470, dn, PX[ds], 400, WHITE_A(205), 0, al, LH[ds]); }
      if (pl) play_line(b, &b->viewIt, tx, cy + pTop, 24, 1, al); /* (Play from Home: the pill at the glass's foot, as Unfold's) */
      gfx_opacity_pop(); gfx_clip_pop(); } }
  if (active) { gfx_ring_out(ux - 4, cy - 4, uw + 8, uh + 8, R + 4, 5, WHITE_A(255)); float hp = app_hold_progress(); if (hp > 0) hold_trace_draw(ux, cy, uw, uh, R, ease_apply(EASE_IN_OUT, hp)); } /* (focused and held: Unfold's ring and the hold's trace round the unit) */
  gfx_opacity_pop(); }
static void fy_draw(Board *b) {
  float ua = FY.up.v; int n = b->nfeat; if (ua <= 0.003f || n <= 0 || !fy_car(b)) return; if (n > NFEAT) n = NFEAT;
  int rtl = app_rtl(), act = spotOn(b) && !topNav.active, fi = b->featIdx >= 0 && b->featIdx < n ? b->featIdx : 0, live = ua > 0.6f; float el = (float)(app_now() - FY.inAt), nx = nudge_x(&FY.nd), uk = FY.uk.v;
  fy_words(); gfx_opacity_push(ua);
  /* the moments: quiet pills; the one in use lit, its glass sliding from one to the next as another is taken (the only
     highlight); a ring round it while the pills have the focus */
  { float pk = fy_pill_on() ? FY.pk.v : FY.trail ? 1 : 0, h = FY_PILL_H, y = FY_PILL_Y, k0 = FY.inKind ? 1 : ease_apply(EASE_CSS_EASEOUT, clampf(el / 0.4f, 0, 1));
    if (pk > 0.003f) { gfx_opacity_push(pk * k0); gfx_offset_push(0, 12 * (1 - k0));
      if (FY.trail) { const char *t = FY.trailLab; float w = 26 + 26 + 10 + text_width(t, 24, 700, 0) + 26; if (w > SB_W - 2 * FY_X0) w = SB_W - 2 * FY_X0; float x = SB_W / 2 - w / 2; /* More like this: one pill with the title it is about, marked as a chosen filter is */
        gfx_rrect(x, y, w, h, h / 2, WHITE_A(24)); gfx_ring(x, y, w, h, h / 2, 2, col_alpha(ACC2, 0.9f)); icon_draw("similar", rtl ? x + w - 26 - 26 : x + 26, y + h / 2 - 13, 26, WHITE_A(255)); text_draw(t, rtl ? x + 26 : x + 26 + 26 + 10, y + h / 2 - text_line_height(24) / 2, 24, 700, WHITE_A(255), 0, w - 26 - 26 - 10 - 26, ALIGN_LEFT); }
      else if (FY.n > 0) { /* the strip's pills: quiet glass, a faint outline; the moment in use marked as a chosen filter is (its accent
         ring); with the focus on them, the accent glass glides to the one landed on and it grows a little */
        float ox = FY.focus ? nx : 0, tot = 0; int cho = fy_chosen(), foc = FY.focus && act; for (int i = 0; i < FY.n; i++) tot += FY.cw[i] + (i ? 12 : 0);
        { float x = SB_W / 2 - tot / 2; for (int i = 0; i < FY.n; i++) { FY.cx[i] = rtl ? SB_W - x - FY.cw[i] : x; x += FY.cw[i] + 12; } }
        float mak = FY.ma.v; if (FY.more && FY.idx >= 0 && FY.idx < FY.n && FY.ch[FY.idx] != TMD_MORE) fy_more_close(); /* (focus left More) */
        int tgt = FY.focus && FY.idx >= 0 && FY.idx < FY.n ? FY.idx : cho; /* (the glass: on the pill with the focus; More can have it without being taken) */
        if (FY.more || mak > 0.003f) { /* More open: its line, More then the moods it holds, centred (scrolled to the focused one past the screen) */
          if (FY.mGen != (float)i18n_gen()) { FY.mGen = (float)i18n_gen(); for (int i = 0; i < FY.mn; i++) FY.mw[i] = 26 + 26 + 10 + text_width(taste_moment_name(FY.mc[i]), 24, 700, 0) + 26; }
          int mo = -1; for (int i = 0; i < FY.n; i++) if (FY.ch[i] == TMD_MORE) mo = i; float mw0 = mo >= 0 ? FY.cw[mo] : 0, tot2 = mw0; for (int i = 0; i < FY.mn; i++) tot2 += 12 + FY.mw[i];
          float x = SB_W / 2 - tot2 / 2, avail = SB_W - 2 * FY_X0; if (tot2 > avail) { float f = FY_X0 + mw0 + 12; for (int i = 0; i < FY.mi; i++) f += FY.mw[i] + 12; float over = f + FY.mw[FY.mi] - (SB_W - FY_X0); x = FY_X0 - (over > 0 ? over : 0); }
          float mxs = x + mw0 + 12; for (int i = 0; i < FY.mn; i++) { FY.mx[i] = rtl ? SB_W - mxs - FY.mw[i] : mxs; mxs += FY.mw[i] + 12; }
          if (FY.more) { float tx = FY.mx[FY.mi], tw = FY.mw[FY.mi]; if (fabsf(FY.hx.to - tx) > 0.5f || fabsf(FY.hw.to - tw) > 0.5f) { tween_to(&FY.hx, tx, GLIDE_DUR, GLIDE_EASE); tween_to(&FY.hw, tw, GLIDE_DUR, GLIDE_EASE); } }
          gfx_opacity_push(mak); gfx_clip_push(FY_X0 - 24, y - 12, SB_W - 2 * FY_X0 + 48, h + 24);
          if (mo >= 0) { float px = rtl ? SB_W - x - mw0 : x; gfx_rrect(px, y, mw0, h, h / 2, WHITE_A(24)); gfx_ring(px, y, mw0, h, h / 2, 2, col_alpha(ACC2, 0.9f)); /* (More, open: marked as an open filter pill is) */
            icon_draw(taste_moment_icon(TMD_MORE), rtl ? px + mw0 - 26 - 26 : px + 26, y + h / 2 - 13, 26, WHITE_A(255)); text_draw(taste_moment_name(TMD_MORE), rtl ? px + 26 : px + 26 + 26 + 10, y + h / 2 - text_line_height(24) / 2, 24, 700, WHITE_A(255), 0, 0, ALIGN_LEFT); }
          float ggx = FY.hx.v + ox, ggw = FY.hw.v; if (FY.more && FY.focus) lglass_accent(ggx, y, ggw, h, h / 2, 1);
          for (int i = 0; i < FY.mn; i++) { float px = FY.mx[i] + ox, w = FY.mw[i], cov = FY.more && FY.focus ? hl_over(ggx, ggw, px, w) : 0; if (cov <= 0.001f) { gfx_rrect(px, y, w, h, h / 2, WHITE_A(18)); gfx_ring(px, y, w, h, h / 2, 1, WHITE_A(36)); }
            uint32_t tc = col_mix(WHITE_A(225), ACC_FG, cov);
            icon_draw(taste_moment_icon(FY.mc[i]), rtl ? px + w - 26 - 26 : px + 26, y + h / 2 - 13, 26, tc);
            text_draw(taste_moment_name(FY.mc[i]), rtl ? px + 26 : px + 26 + 26 + 10, y + h / 2 - text_line_height(24) / 2, 24, 700, tc, 0, 0, ALIGN_LEFT);
            if (live && FY.more) hit_add(px, y, w, h, fy_more_ptr, NULL, 0, i); }
          gfx_clip_pop(); gfx_opacity_pop(); }
        if (mak > 0.997f) { gfx_offset_pop(); gfx_opacity_pop(); goto fy_pills_done; }
        gfx_opacity_push(1 - mak);
        if (!FY.more && tgt >= 0) { float tx = FY.cx[tgt], tw = FY.cw[tgt]; if (!FY.hSet || (FY.inKind == 0 && el < 0.05f)) { tween_set(&FY.hx, tx); tween_set(&FY.hw, tw); FY.hSet = 1; } else if (fabsf(FY.hx.to - tx) > 0.5f || fabsf(FY.hw.to - tw) > 0.5f) { tween_to(&FY.hx, tx, GLIDE_DUR, GLIDE_EASE); tween_to(&FY.hw, tw, GLIDE_DUR, GLIDE_EASE); } }
        float ga = FY.sk.v * (FY.more ? 0 : 1), sc = 1 + 0.1f * ga, gx = FY.hx.v + ox, gw = FY.hw.v, gcx = gx + gw / 2, gcy = y + h / 2, sgx = gcx - gw * sc / 2, sgw = gw * sc, sgy = gcy - h * sc / 2, sgh = h * sc; /* (ga: the pills have the focus) */
        for (int i = 0; i < FY.n; i++) { float px = FY.cx[i] + ox, w = FY.cw[i]; int set = i == cho; gfx_rrect(px, y, w, h, h / 2, WHITE_A(foc ? 24 : 18)); gfx_ring(px, y, w, h, h / 2, set && !FY.focus ? 2 : 1, set && !FY.focus ? col_alpha(ACC2, 0.9f) : WHITE_A(36)); } /* (the mood in use ringed only while the pills don't have the focus: on them, the glass is the one highlight, More too) */
        /* the words: each pill's grow with the glass over it (about its own centre, the same both sides of the glass's edge),
           plain outside the glass and in its colours inside it: cut cleanly at its edges as it glides */
        if (ga > 0.003f && tgt >= 0) lglass_accent(sgx, sgy, sgw, sgh, sgh / 2, ga);
        for (int pass = 0; pass < (ga > 0.003f && tgt >= 0 ? 3 : 1); pass++) {
          if (pass == 0 && ga > 0.003f && tgt >= 0) gfx_clip_push(0, y - 12, sgx > 0 ? sgx : 0, h + 24); else if (pass == 1) gfx_clip_push(sgx + sgw, y - 12, SB_W - sgx - sgw, h + 24); else if (pass == 2) gfx_clip_push(sgx, sgy, sgw, sgh);
          for (int i = 0; i < FY.n; i++) { float px = FY.cx[i] + ox, w = FY.cw[i], cov = tgt >= 0 ? hl_over(gx, gw, px, w) * ga : 0, sci = 1 + 0.1f * cov; if (pass == 2 && cov <= 0) continue;
            uint32_t tc = pass == 2 ? col_mix(WHITE_A(225), ACC_FG, ga) : WHITE_A(i == cho ? 255 : 225); gfx_scale_push(sci, sci, px + w / 2, y + h / 2);
            icon_draw(taste_moment_icon(FY.ch[i]), rtl ? px + w - 26 - 26 : px + 26, y + h / 2 - 13, 26, tc);
            text_draw(taste_moment_name(FY.ch[i]), rtl ? px + 26 : px + 26 + 26 + 10, y + h / 2 - text_line_height(24) / 2, 24, 700, tc, 0, 0, ALIGN_LEFT); gfx_scale_pop(); }
          if (ga > 0.003f && tgt >= 0) gfx_clip_pop(); }
        for (int i = 0; i < FY.n; i++) if (live && pk > 0.6f && !FY.more) hit_add(FY.cx[i] + ox, y, FY.cw[i], h, fy_pill_ptr, NULL, 0, i);
        gfx_opacity_pop(); }
      gfx_offset_pop(); gfx_opacity_pop(); fy_pills_done:; } }
  /* the shelf: one row of posters, all Unfold's size; the focused one lifts, and at rest opens into Unfold's unit */
  float hp = app_hold_progress(), sd = (rtl ? -1.f : 1.f) * (FY.inDir ? (float)FY.inDir : 1.f);
  gfx_clip_push(0, FY_TOP - 40, SB_W, FY_CH + 80);
  for (int i = 0; i < n; i++) { if (i == fi) continue; float x = fy_x(b, i) + (FY.focus ? 0 : nx), wi = fy_w(b, i); if (x > SB_W || x + wi < 0) continue;
    if (i == FY.prev && FY.ok.v > 0.003f) { float ca = 1 - sstep(0.15f, 0.35f, FY.ok.v), cx = rtl ? x + wi - FY_CW : x; if (ca > 0.003f) { gfx_opacity_push(ca); card_draw_wh(&b->feat[i], cx, FY_TOP, FY_CW, FY_CH, 0, 0, 1); gfx_opacity_pop(); } fy_unit(b, &b->feat[i], x, FY_TOP, wi, FY.ok.v, 0); if (live) hit_add(x, FY_TOP, wi, FY_CH, fy_card_ptr, NULL, 0, i); continue; } /* (the unit the focus left, folding) */
    int rank = i - (int)FY.pos.v; float ek = ease_apply(EASE_CSS_EASEOUT, clampf((el - 0.04f * (rank < 0 ? 0 : rank)) / 0.34f, 0, 1)); if (ek <= 0.004f) continue;
    gfx_opacity_push(ek); gfx_offset_push(FY.inKind ? sd * 60 * (1 - ek) : 0, FY.inKind ? 0 : 24 * (1 - ek)); unsigned long long lk = lift_key(&FY, i);
    lift_begin(lk, 0, 0, x, FY_TOP, FY_CW, FY_CH, CARD_R); card_draw_wh(&b->feat[i], x, FY_TOP, FY_CW, FY_CH, 0, 0, 1); lift_end(lk, x, FY_TOP, FY_CW, FY_CH, CARD_R);
    gfx_offset_pop(); gfx_opacity_pop(); if (live) hit_add(x, FY_TOP, FY_CW, FY_CH, fy_card_ptr, NULL, 0, i); }
  { const Item *it = &b->feat[fi]; int foc = act && !FY.focus; float x = fy_x(b, fi) + (FY.focus ? 0 : nx), w = FY_CW + (FY_UW - FY_CW) * uk, ek = ease_apply(EASE_CSS_EASEOUT, clampf(el / 0.34f, 0, 1)); unsigned long long lk = lift_key(&FY, fi);
    gfx_opacity_push(ek); gfx_offset_push(FY.inKind ? sd * 60 * (1 - ek) : 0, FY.inKind ? 0 : 24 * (1 - ek));
    float ca = 1 - sstep(0.15f, 0.35f, uk); /* (the poster hands over to the unit as it opens, standing where it stood) */
    if (ca > 0.003f) { float cx = rtl ? x + w - FY_CW : x; gfx_opacity_push(ca); lift_begin(lk, foc && uk < 0.01f, foc && uk < 0.01f ? hp : 0, cx, FY_TOP, FY_CW, FY_CH, CARD_R); card_draw_wh(it, cx, FY_TOP, FY_CW, FY_CH, 0, 0, 1); lift_end(lk, cx, FY_TOP, FY_CW, FY_CH, CARD_R);
      if (foc && hp > 0 && uk < 0.01f) hold_trace_draw(cx, FY_TOP, FY_CW, FY_CH, CARD_R, ease_apply(EASE_IN_OUT, hp)); gfx_opacity_pop(); }
    if (uk > 0.003f) fy_unit(b, it, x, FY_TOP, w, uk, foc);
    if (live) hit_add(x, FY_TOP, w, FY_CH, fy_card_ptr, NULL, 0, fi);
    gfx_offset_pop(); gfx_opacity_pop(); }
  gfx_clip_pop();
  gfx_opacity_pop(); }
static void fy_enter(Board *b) { /* Discover opens: the shelf where it rests, its posters rising in */
  FY.focus = 0; int want = fy_car(b) && spotLike(b); tween_set(&FY.up, want); tween_set(&b->spotY, FY_PUSH * want); tween_set(&FY.pk, fy_pill_on() && FY.n ? 1 : 0); if (b->nfeat && b->featIdx >= b->nfeat) b->featIdx = 0; fy_snap(b); fy_in(0); }
static void fy_tick(Board *b, float dt) {
  tween_tick(&FY.up, dt); tween_tick(&FY.pos, dt); tween_tick(&FY.pk, dt); tween_tick(&FY.uk, dt); tween_tick(&FY.ok, dt); tween_tick(&FY.sk, dt); tween_tick(&FY.ma, dt); if (FY.more && (!FY.focus || topNav.active || !spotOn(b))) fy_more_close(); tween_tick(&FY.hx, dt); tween_tick(&FY.hw, dt); nudge_tick(&FY.nd, dt);
  if (b->kind == 1 && FY.up.v > 0.003f && fy_car(b)) uf_frost_tick(); /* (the unit's glass made here too: Unfold makes its own) */
  if (b->kind != 1) return;
  /* More open: the choice the focus rests on (0.45 s) shows its posters, as a pill landed on does; More stays open */
  if (FY.more && FY.mi >= 0 && FY.mi < FY.mn && FY.mLive != FY.mi + 1 && app_now() - FY.mAt > 0.45) { FY.mLive = FY.mi + 1; int m = FY.mc[FY.mi];
    if (m != FY.M.chosen) { FY.inDir = 1; taste_pick_moment(m); fy_refresh(b); taste_moment(&FY.M); fy_chips(); b->featIdx = 0; fy_snap(b); fy_in(1); } }
  if (!spotOn(b) || !fy_pill_on() || !FY.n || topNav.active) FY.focus = 0; if (!spotOn(b)) FY.ptr = 0;
  if (SB_TASTE_ROW) {
    /* new picks: in when the shelf is not being looked at closely (not focused, or idle 8 s) */
    if (!FY.trail && FY.ver != taste_version() && taste_ready() && (!spotOn(b) || app_now() - b->featArmAt > 8 || !FY.on)) { int wasOn = FY.on; fy_refresh(b); if (!wasOn && FY.on) { fy_in(0); if (spotOn(b)) feat_arm(b); } }
    /* the pills follow the clock (checked once a minute) and the language */
    static double mAt; static unsigned lg; int lang = lg != i18n_gen(); lg = i18n_gen();
    if (FY.on && !FY.trail && (lang || app_now() - mAt > 60)) { mAt = app_now(); TasteMoment m; taste_moment(&m); if (m.chosen != FY.M.chosen) fy_refresh(b); else { FY.M = m; fy_chips(); } } }
  /* the scroll follows the focused poster; a poster pointed at: nothing moves under the hand */
  int n = b->nfeat; if (n > 0) { if (b->featIdx < 0 || b->featIdx >= n) b->featIdx = 0; if (!FY.ptr) tween_to(&FY.pos, fy_first(n, b->featIdx), UF_T_COL, EASE_EMPH); }
  /* the focused poster opens into its unit at once (Unfold's); it folds while the focus is on the strip or the bar */
  { int open = fy_car(b) && spotOn(b) && !topNav.active && app_overlay == NULL && FY.up.v > 0.9f; /* (on the pills too: each moment's line and first pick seen while choosing) */ if (open && FY.uk.to < 0.5f) tween_to(&FY.uk, 1, UF_T_COL, EASE_EMPH); else if (!open && FY.uk.to > 0.5f) tween_to(&FY.uk, 0, UF_T_COL, EASE_EMPH);
    if (FY.ok.v <= 0.001f && FY.ok.to <= 0.001f) FY.prev = -1;
    tween_to(&FY.sk, FY.focus && spotOn(b) && !topNav.active ? 1 : 0, 0.2f, EASE_CSS_EASE); }
  /* showing while the focus is on it or on the strip; in the grid it gives way to the selected poster's face */
  int want = fy_car(b) && (spotLike(b) || (b->ptrHold && FY.up.to > 0.5f)); tween_to(&FY.up, want ? 1 : 0, 0.3f, EASE_CSS_EASE); tween_to(&FY.pk, fy_pill_on() && FY.n ? 1 : 0, 0.26f, EASE_CSS_EASE); }
static void feat_fill(Board *b) {
  if (b->kind != 1 || b->nfeat || b->featLoad) return; if (fy_fill(b)) return; FY.on = 0; b->featLoad = 1; b->featGotM = b->featGotS = 0;
  time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); char u[200];
  snprintf(u, sizeof u, CINEMETA "/catalog/movie/year/genre=%d.json", tm.tm_year + 1900); sb_catalog_url(u, "movie", 20, on_feat, (void *)0);
  sb_catalog_url(CINEMETA "/catalog/series/top.json", "series", 20, on_feat, (void *)1);
}
#define FEAT_SECS 5.0 /* the spotlight moves on by itself after this long (its current dot fills up meanwhile) */
static void feat_arm(Board *b) { if (b->kind == 1) { b->featArmAt = app_now(); b->featAt = b->featArmAt + FEAT_SECS; } }
static void feat_go(Board *b, int step) { int n = b->nfeat; if (!n) return; b->swDir = step > 0 ? 1 : -1; b->featIdx = (b->featIdx + step + n) % n; hero_soon(b, 1); feat_arm(b); } /* (it swipes the way it goes) */
static int first_visible_row(Board *b, int from, int dir) { for (int i = from; i >= 0 && i < b->n; i += dir) if (!b->rows[i].hidden && !b->rows[i].closing && !b->rows[i].shelved) return i; return -1; }

/* ---- the hero ---- */
static void hero_soon(Board *b, int ms) { b->heroAt = app_now() + (ms > 80 ? 80 : ms) / 1000.0; b->heroPending = 1;
  const Item *it = focused_of(b); if (it) { char pu[512], lu[512]; accent_tint_fetch(it->id, sb_poster_of(it, pu, sizeof pu), sb_logo_of(it, lu, sizeof lu)); } }
static Item *item_at(Board *b, int row, int col) {
  if (row == FEAT_ROW) return col < b->nfeat ? &b->feat[col] : NULL; /* a spotlight title */
  if (row >= b->n || col >= b->rows[row].items.n) return NULL; return &b->rows[row].items.items[col];
}
static void on_meta(cJSON *m, void *ud) {
  uintptr_t t = (uintptr_t)ud; Board *b = &boards[(t >> 31) & 1]; int row = (t >> 20) & 127, col = (t >> 8) & 0xfff; unsigned gen = t & 0xff;
  if (!m || (row != FEAT_ROW && (b->gen & 0xff) != gen)) return; Item *it = item_at(b, row, col); if (!it) return;
  if (!it->description[0]) { const char *d = cJSON_GetStringValue(cJSON_GetObjectItem(m, "description")); if (d) snprintf(it->description, sizeof it->description, "%s", d); }
  /* the details' facts are what the title page shows (a catalog can list a series' total running time where the
     details give an episode's): the line follows them, keeping the catalog's rating when the details have none */
  { char dl[96]; sb_meta_line(m, dl, sizeof dl); if (dl[0]) { const char *oi = strstr(it->metaLine, "IMDb "); if (!strstr(dl, "IMDb") && oi) { size_t l = strlen(dl); snprintf(dl + l, sizeof dl - l, "   %s", oi); }
      if (strcmp(dl, it->metaLine)) snprintf(it->metaLine, sizeof it->metaLine, "%s", dl); } }
  if (b->heroSet && !strcmp(b->hero.id, it->id)) { snprintf(b->hero.description, sizeof b->hero.description, "%s", it->description); snprintf(b->hero.metaLine, sizeof b->hero.metaLine, "%s", it->metaLine); b->heroVer++; }
}
static void meta_ask(Board *b, int row, int col) { Item *it = item_at(b, row, col); if (!it || !it->id[0]) return; /* (the details also when the catalog gave words: their facts are the title page's) */
  sb_meta(it->type, it->id, on_meta, (void *)(uintptr_t)(((uintptr_t)(b - boards) << 31) | ((uintptr_t)row << 20) | ((uintptr_t)(col & 0xfff) << 8) | (uintptr_t)(b->gen & 0xff))); }
static void logo_src(const Item *it, char *out, size_t cap) { const TmdbLoc *L = tmdb_loc(it->type, it->id, 1); if (L && L->logo && L->logo[0]) snprintf(out, cap, "%s", L->logo); else sb_logo_of(it, out, cap); }
/* the text art of the titles the hero may show next, asked for well before (at the exact size it is drawn: one
   decode, ready when the hero changes): every spotlight title, and the cards around the focus in its row and the
   rows next to it. Asked again every half second, so translated art that turns up later is fetched too and what
   is near stays recently used */
static void logos_ahead(Board *b, int force) {
  static double at[2]; double now = app_now(); int bi = (int)(b - boards); if (!force && now - at[bi] < 0.5) return; at[bi] = now;
  char lu[512];
  for (int i = 0; i < b->nfeat; i++) { logo_src(&b->feat[i], lu, sizeof lu); if (lu[0]) img_prefetch_pri(lu, 520, 175); }
  for (int ri = b->rowIdx - 1; ri <= b->rowIdx + 2; ri++) { if (ri < 0 || ri >= b->n || b->rows[ri].hidden) continue; Row *r = &b->rows[ri];
    for (int c = r->col - 2; c <= r->col + 8; c++) { if (c < 0 || c >= r->items.n) continue; logo_src(&r->items.items[c], lu, sizeof lu); if (lu[0]) img_prefetch_pri(lu, 520, 175); } }
}
/* a channel or All channels: no film details to wait for, a logo worth waiting for (never its name first), slower softer fades */
static int hero_live(const Item *it) { return live_type(it->type) || !strcmp(it->id, LIVE_ALL_ID); }
static float fade_out(const Board *b) { return hero_live(&b->hero) ? 0.20f : 0.12f; }
static float fade_in(const Board *b) { return hero_live(&b->hero) ? 0.34f : 0.20f; }
static double logo_wait(const Item *it) { return hero_live(it) ? 2.0 : 1.1; }
/* what the hero would show now (the translation and the logo as far as they are in) */
static void hero_view(Board *b, HeroView *v) {
  const Item *it = &b->hero; const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  snprintf(v->id, sizeof v->id, "%s", it->id); snprintf(v->type, sizeof v->type, "%s", it->type); logo_src(it, v->logo, sizeof v->logo); v->wait = 0;
  if (v->logo[0]) { if (img_failed(v->logo)) v->logo[0] = 0; else if (!img_loaded(v->logo)) { img_get(v->logo, 520, 175, NULL); v->wait = app_now() - b->heroT0 < logo_wait(it); v->logo[0] = 0; } } /* no art by 1.1 s (a channel: 2 s): the name */
  snprintf(v->name, sizeof v->name, "%s", L && L->name && L->name[0] ? L->name : it->name);
  snprintf(v->metaName, sizeof v->metaName, "%s", L && L->name && L->name[0] && !(L->logo && L->logo[0]) && strcmp(L->name, it->name) ? L->name : "");
  snprintf(v->metaLine, sizeof v->metaLine, "%s", it->metaLine);
  snprintf(v->desc, sizeof v->desc, "%s", L && L->overview && L->overview[0] ? L->overview : it->description);
  unsigned h = 2166136261u; const char *parts[6] = { v->logo, v->wait ? "W" : "T", v->logo[0] ? "" : v->name, v->metaName, v->metaLine, hero_live(it) ? "" : v->desc }; /* (a channel's words arriving late never fade it again) */
  for (int i = 0; i < 6; i++) { for (const char *p = parts[i]; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u; h = (h ^ 0x1f) * 16777619u; }
  v->sig = h;
}
/* a description fitted to at most maxL lines of w (px, weight 400), never cut inside a word: whole when it fits; else as
   many whole sentences as fill at least maxL - 1 lines; else whole words and an ellipsis. *nl: its lines. Worked out once
   per text (a few cached) */
static const char *desc_fit_w(const char *d, float w, int maxL, int px, int wt, int *nl) {
  static struct { unsigned h; int n; char out[1024]; } C[4]; static int rr;
  unsigned h = 2166136261u; for (const char *p = d; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u; h = (h ^ (unsigned)maxL) * 16777619u; h = (h ^ (unsigned)w) * 16777619u; h = (h ^ (unsigned)px) * 16777619u; h = (h ^ (unsigned)wt) * 16777619u; h ^= i18n_gen() * 2654435761u;
  for (int i = 0; i < 4; i++) if (C[i].h == h && C[i].out[0]) { *nl = C[i].n; return C[i].out; }
  int k = rr; rr = (rr + 1) & 3; C[k].h = h; char *o = C[k].out; size_t cap = sizeof C[k].out, L = strlen(d);
  int n = text_wrap_count(d, w, maxL + 1, px, wt, 0);
  if (n <= maxL || L >= cap - 8) { snprintf(o, cap, "%s", d); C[k].n = n < maxL ? n : maxL; *nl = C[k].n; return o; } /* (fits; or too long to hold: the wrap's own cut) */
  char t[1024];
  for (size_t e = L; e > 0; e--) { /* whole sentences, the longest that fits */
    char c = d[e - 1]; if (!(c == '.' || c == '!' || c == '?') || (e < L && d[e] != ' ')) continue;
    memcpy(t, d, e); t[e] = 0; int m = text_wrap_count(t, w, maxL + 1, px, wt, 0);
    if (m <= maxL) { if (m >= maxL - 1 || maxL == 1) { snprintf(o, cap, "%s", t); C[k].n = m; *nl = m; return o; } break; } }
  int sp[256], ns = 0; for (size_t i = 1; i < L && ns < 256; i++) if (d[i] == ' ' && d[i - 1] != ' ') sp[ns++] = (int)i; /* whole words: the most that fit with the ellipsis */
  int lo = 0, hi = ns - 1, best = -1;
  while (lo <= hi) { int mid = (lo + hi) / 2, e = sp[mid]; while (e > 0 && strchr(",;:-", d[e - 1])) e--;
    memcpy(t, d, (size_t)e); memcpy(t + e, "\xe2\x80\xa6", 4); if (text_wrap_count(t, w, maxL + 1, px, wt, 0) <= maxL) { best = mid; lo = mid + 1; } else hi = mid - 1; }
  if (best < 0) { snprintf(o, cap, "%s", d); C[k].n = maxL; *nl = maxL; return o; }
  int e = sp[best]; while (e > 0 && strchr(",;:-", d[e - 1])) e--; memcpy(o, d, (size_t)e); memcpy(o + e, "\xe2\x80\xa6", 4);
  C[k].n = text_wrap_count(o, w, maxL, px, wt, 0); *nl = C[k].n; return o; }
#define desc_fit(d, w, maxL, px, nl) desc_fit_w(d, w, maxL, px, 400, nl)
#define CI_DESC_W 720.0f
/* Cinema's description: always whole, never cut. Up to six lines of 24 over 720; longer, 22 over 860 (as many lines as
   it takes, the block growing upward). px, w, its line height and lines out */
static void ci_desc_fit(const char *d, int *px, float *w, float *lh, int *n) { *px = 27; *w = 760; *lh = 38; *n = 0; if (!d[0]) return; /* (27 on 38: read from the sofa) */
  int m = text_wrap_count(d, 760, 6, 27, 400, 0); if (m <= 5) { *n = m; return; }
  *px = 24; *w = 880; *lh = 34; *n = text_wrap_count(d, 880, 64, 24, 400, 0); }
/* Classic: the title's art in a box of its own height (its foot always at the same place), the facts line and the
   description under it, the Play pill fixed over the rows: the description gets the room between, whole, as large as it
   fits (27, 24, then 22 px); only if it does not fit even then, as many whole sentences as do */
#define CL_ART 120.0f
static float play_h(int px);
static int play_pill(Board *b);
static float cl_desc_room(Board *b) { float metaH = text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34, top = HERO_Y + 14 + CL_ART + 20 + metaH + 12;
  return (play_pill(b) ? rows_top(b) - 18 - play_h(26) - 12 : rows_top(b) - 14) - top; }
static void cl_desc_fit(const char *d, float room, int *px, float *lh, int *n, const char **txt) { static const int P[3] = { 27, 24, 22 }; *txt = d; *n = 0; *px = 27; *lh = 27 * 1.45f; if (!d[0]) return;
  for (int i = 0; i < 3; i++) { float l = P[i] * 1.45f; int maxL = (int)(room / l); if (maxL < 1) continue; int m = text_wrap_count(d, HERO_W, maxL + 1, P[i], 400, 0); if (m <= maxL) { *px = P[i]; *lh = l; *n = m; return; } }
  int maxL = (int)(room / (22 * 1.45f)); if (maxL < 1) maxL = 1; *px = 22; *lh = 22 * 1.45f; *txt = desc_fit_w(d, HERO_W, maxL, 22, 400, n); }
/* the description's lines all rasterised, as each face draws it (the missing ones are asked for) */
/* Home's words: Classic across the hero's width; the other layouts as wide and as many lines as their own (st: the layout shown) */
static int desc_ready(Board *b, const char *d) { int st = b->kind == 0 ? style_shown() : 0; if (!d[0]) return 1; if (b->kind == 1) return text_wrapped_ready(d, 1080, 2, DESC_PX, 400, 0);
  if (st == LY_CINEMA) { int n, px; float w, lh; ci_desc_fit(d, &px, &w, &lh, &n); return text_wrapped_ready(d, w, n, px, 400, 0); }
  if (st == LY_UNFOLD) { int n; const char *f = desc_fit(d, 470, 4, 22, &n); return text_wrapped_ready(f, 470, n, 22, 400, 0); }
  { int px, n; float lh; const char *t; cl_desc_fit(d, cl_desc_room(b), &px, &lh, &n, &t); return text_wrapped_ready(t, HERO_W, n, px, 400, 0); } }
/* an episode's "S2 E4" (a series' card in Continue Watching or Upcoming) */
static void ep_tag(const Item *it, char *out, size_t cap) { out[0] = 0; if (live_type(it->type) || (!it->cw && it->airAt <= 0)) return; const char *c = strrchr(it->videoId, ':'); if (!c) return;
  int ep = atoi(c + 1); if ((!strncmp(it->videoId, "kitsu:", 6) || !strncmp(it->videoId, "mal:", 4) || !strncmp(it->videoId, "anilist:", 8)) && c > strchr(it->videoId, ':')) { if (ep > 0) snprintf(out, cap, "E%d", ep); return; } /* (an anime id, "kitsu:43806:7": no season, as its card says) */
  const char *p = c - 1; while (p > it->videoId && *p != ':') p--; if (*p == ':') snprintf(out, cap, "S%d E%d", atoi(p + 1), ep); }
/* the title put in: its card, its place in its row, the line over its name (its row in capitals, an episode's number
   and time left; a Top 10 its rank) */
static void hero_kick(Board *b) {
  b->viewIt = b->hero; b->kick[0] = b->kickU[0] = b->vEp[0] = b->vLeft[0] = 0; b->vCol = b->vN = 0; if (b->kind != 0) return;
  const Row *r = NULL; int c = -1;
  for (int pass = 0; pass < 2 && !r; pass++) for (int i = pass ? 0 : b->rowIdx; i >= 0 && i < b->n && !r; i++) { const Row *q = &b->rows[i]; for (int j = 0; j < q->items.n; j++) if (!strcmp(q->items.items[j].id, b->hero.id)) { r = q; c = j; break; } if (!pass) break; } /* (its own row first, then any) */
  if (!r) return; b->vCol = c + 1; b->vN = r->items.n;
  ep_tag(&b->hero, b->vEp, sizeof b->vEp);
  if (b->hero.cw || b->hero.airAt > 0) { CardPrep cp; card_prep(&cp, &b->hero, 1, NULL); snprintf(b->vLeft, sizeof b->vLeft, "%s", cp.left); }
  char t[200]; snprintf(t, sizeof t, "%s", T(r->title)); size_t l = strlen(t);
  snprintf(b->kickU, sizeof b->kickU, "%s", b->vEp); text_upper(b->kickU, sizeof b->kickU); /* (Unfold: the row's title is just above; only an episode's number) */
  if (b->vEp[0]) { snprintf(t + l, sizeof t - l, "  \xc2\xb7  %s", b->vEp); l = strlen(t); }
  if (b->vLeft[0]) { snprintf(t + l, sizeof t - l, "  \xc2\xb7  %s", b->vLeft); l = strlen(t); }
  else if (r->shape == SH_TOP && c < 10) { snprintf(t + l, sizeof t - l, "  \xc2\xb7  #%d", c + 1); l = strlen(t); }
  text_upper(t, sizeof t); snprintf(b->kick, sizeof b->kick, "%s", t); }
static const char *hero_key(const Board *b) { static char k[80]; snprintf(k, sizeof k, "logo:%s", b->view.id); return k; } /* (the title shown: the next one waits for its fade) */
static void hero_put(Board *b) {
  int late = b->view.wait; hero_view(b, &b->view); b->viewVer++; b->inVer = b->heroVer - 1; /* the next idle frame compares once */
  hero_kick(b);
  if (late && b->view.logo[0]) { tween_set(&b->logoIn, 0); tween_to(&b->logoIn, 1, 0.3f, EASE_CSS_EASEOUT); } /* a logo that came late fades in */
  else if (b->kind == 1 && b->view.logo[0] && !sx_arrived(hero_key(b))) { tween_set(&b->logoIn, 0); tween_to(&b->logoIn, 1, 0.45f, EASE_CSS_EASE); } /* Discover's big logo: a soft fade of its own, never a pop over the picture */
  else tween_set(&b->logoIn, 1);
  b->heroSpot = spotLike(b); b->heroShown = 1; b->aheadDone = 0; /* Discover's layouts come and go with the content, while the hero is invisible */
  if (desc_ready(b, b->view.desc)) { b->fadeHold = 0; tween_to(&b->heroA, 1, fade_in(b), EASE_CSS_EASEOUT); } else b->fadeHold = app_now() + 0.15; /* every line in the same fade */
}
static void hero_apply(Board *b) {
  if (cur() != b) return; const Item *it = focused_of(b); if (!it && filtOn(b) && b->nfeat) it = &b->feat[b->featIdx % b->nfeat]; /* the strip: the spotlight's title stays */
  if (!it) { tween_to(&b->heroA, 0, 0.12f, EASE_CSS_EASEIN); b->heroSet = 0; return; } /* nothing to show yet: never the previous screen's title */
  int again = b->heroSet && b->heroShown && !strcmp(b->hero.id, it->id) && b->heroPhase == HP_IDLE && b->heroSpot == spotLike(b); /* back from its page: it is already there */
  char bgu[512], pu[512]; sb_bg_mid(it, bgu, sizeof bgu); sb_poster_of(it, pu, sizeof pu);
  int fast = b->fastBg; b->fastBg = 0; /* entering a board: show its backdrop right away */
  float idle = app_idle(), rest = 0.12f; int delay = (app_splash_done && !fast) ? (int)((rest - idle) * 1000) : 0; if (delay < 0) delay = 0;
  bg_set(bgu, delay, pu); /* shown ~0.4 s after the last move (Home's other layouts: 0.22 s; Unfold draws it in its unit, the page itself flat) */
  if (spotOn(b) && b->nfeat) { char lu[512]; accent_scope(it->id, pu, sb_logo_of(it, lu, sizeof lu)); snprintf(b->scoped, sizeof b->scoped, "%s", it->id); } /* the spotlight wears each title's colours; its dot moves in the same moment */
  { int sp = spotLike(b) && b->nfeat; meta_ask(b, sp ? FEAT_ROW : b->rowIdx, sp ? b->featIdx % b->nfeat : b->rows[b->rowIdx].col); }
  if (again) { b->hero = *it; b->heroVer++; return; }
  float fo = fade_out(b); if (hero_live(it) && fo < 0.20f) fo = 0.20f; /* (into a channel: the softer one too) */
  b->hero = *it; b->heroVer++; b->heroSet = 1; b->heroShown = 0; b->heroPhase = HP_GATHER; b->heroT0 = app_now(); b->fadeHold = 0; b->heroFo = fo;
  tween_to(&b->heroA, 0, fo, EASE_CSS_EASEIN);
  { char lu[512]; logo_src(it, lu, sizeof lu); if (lu[0]) img_prefetch_pri(lu, 520, 175); } /* (the view shown keeps its own logo until it has faded out: it swapped in under the old words) */
}
/* the neighbours' details and logos while the remote rests: the hero then shows them at once, in one fade */
static int uf_carry_col(Board *b, int from, int to);
static void uf_frost_want(const char *url, int w, int h); static int uf_land(const Item *it, char *bu, size_t cap); static int ufWantN;
/* Unfold: the glass a unit a key away will open with (its backdrop's frost, or its poster's when it has no landscape picture) */
static void uf_want_for(const Row *o, int c) { if (c < 0 || c >= o->items.n) return; const Item *it = &o->items.items[c]; if (live_type(it->type) || !strcmp(it->id, LIVE_ALL_ID)) return;
  char bu[512], pu[512]; if (uf_land(it, bu, sizeof bu)) uf_frost_want(bu, 1280, 720); else { sb_poster_of(it, pu, sizeof pu); if (WIDE(o)) uf_frost_want(pu, 342, 513); else uf_frost_want(pu, (int)UF_SW, (int)UF_SH); } }
static void hero_ahead(Board *b) {
  if (b->aheadDone || app_idle() < 0.3f || b->rowIdx >= b->n) return; b->aheadDone = 1;
  char bu[512];
  if (spotOn(b)) { if (b->nfeat > 1) { const Item *nx = &b->feat[(b->featIdx + 1) % b->nfeat]; if (sb_bg_mid(nx, bu, sizeof bu)[0]) img_prefetch(bu, 1280, 720); } return; } /* the spotlight's next title, before it turns */
  Row *r = &b->rows[b->rowIdx];
  if (b->kind == 0 && style_shown() == LY_UNFOLD) { int nb[2] = { first_visible_row(b, b->rowIdx + 1, 1), img_budget_mb() >= 80 ? first_visible_row(b, b->rowIdx - 1, -1) : -1 }; /* Unfold: the unit the row below (and above, where memory allows) will open with: its picture there before the key */
    ufWantN = 0; for (int q = 0; q < 2; q++) if (nb[q] >= 0 && nb[q] < b->n && nb[q] != b->rowIdx) { Row *o = &b->rows[nb[q]]; int oc = uf_carry_col(b, b->rowIdx, nb[q]); if (oc < o->items.n && sb_bg_mid(&o->items.items[oc], bu, sizeof bu)[0]) img_prefetch(bu, 1280, 720); uf_want_for(o, oc); }
    uf_want_for(r, r->col + 1); uf_want_for(r, r->col - 1); } /* (their glass made while the remote rests: there from the unit's first frame) */
  if (b->kind == 0 && style_shown() == LY_UNFOLD) for (int d = 1; d >= (img_budget_mb() >= 80 ? -1 : 1); d -= 2) { int c = r->col + d; if (c < 0 || c >= r->items.n) continue; const Item *n = &r->items.items[c]; /* Unfold: the unit the next card opens (and the one before, where memory allows): its landscape picture there before the key */
    if (!live_type(n->type) && (n->background[0] || sb_is_imdb(n->id)) && sb_bg_mid(n, bu, sizeof bu)[0]) img_prefetch(bu, 1280, 720); }
  for (int d = -2; d <= 3; d++) { int c = r->col + d; if (!d || c < 0 || c >= r->items.n) continue; const Item *it = &r->items.items[c];
    if (d >= -1) { meta_ask(b, b->rowIdx, c); char lu[512]; logo_src(it, lu, sizeof lu); if (lu[0]) img_prefetch_pri(lu, 520, 175); }
    int bd = img_budget_mb() >= 80 ? 2 : 1; if (d >= -bd && d <= bd && sb_bg_mid(it, bu, sizeof bu)[0]) img_prefetch(bu, 1280, 720); } /* the backdrops either side, at the size the backdrop draws them: two each way where memory allows, one on a small TV (each is 3.6 MB) */
}
static void hero_tick(Board *b, float dt) {
  tween_tick(&b->heroA, dt); tween_tick(&b->logoIn, dt);
  if (!b->heroSet) return;
  double now = app_now(), el = now - b->heroT0;
  if (b->fadeHold > 0 && (now >= b->fadeHold || desc_ready(b, b->view.desc))) { b->fadeHold = 0; tween_to(&b->heroA, 1, fade_in(b), EASE_CSS_EASEOUT); }
  if (b->heroPhase == HP_GATHER) {
    const Item *it = &b->hero; char lu[512]; logo_src(it, lu, sizeof lu);
    int loc = tmdb_wait(&b->hw, it->type, it->id, 1, TMDB_WAIT_HERO), logo = !lu[0] || img_loaded(lu) || img_failed(lu), meta = it->description[0] != 0 && sb_meta_cached(it->type, it->id) != NULL; /* the details too: their facts, not the catalog's, so the line never changes after it shows */
    if (lu[0] && !logo) img_get(lu, 520, 175, NULL);
    if (loc && logo && meta) { const TmdbLoc *L = tmdb_loc(it->type, it->id, 1); meta = desc_ready(b, L && L->overview && L->overview[0] ? L->overview : it->description); } /* its lines rasterised while it is invisible */
    if (hero_live(it)) { if (el >= b->heroFo + 0.01 && (logo || el >= 1.5)) { b->heroPhase = HP_IDLE; hero_put(b); } return; } /* a channel: its logo only */
    if (el >= b->heroFo + 0.01 && ((loc && logo && meta) || el >= 0.22)) { b->heroPhase = HP_IDLE; hero_put(b); } /* the fade-out is over first */
    return;
  }
  if (b->heroPhase == HP_IDLE && b->heroShown) { hero_ahead(b);
    /* what hero_view reads, cheaply; the view itself is made and compared only when one of them moved */
    const Item *it = &b->hero; const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
    const void *ln = L ? (const void *)L->name : NULL, *lo = L ? (const void *)L->overview : NULL, *ll = L ? (const void *)L->logo : NULL;
    int moved = b->inVer != b->heroVer || b->inL != L || b->inLn != ln || b->inLo != lo || b->inLl != ll;
    if (moved) { logo_src(it, b->inLogo, sizeof b->inLogo); b->inVer = b->heroVer; b->inL = L; b->inLn = ln; b->inLo = lo; b->inLl = ll; }
    int st = !b->inLogo[0] ? 0 : img_failed(b->inLogo) ? 1 : img_loaded(b->inLogo) ? 2 : 3, wait = st == 3 && app_now() - b->heroT0 < logo_wait(it);
    if (st != b->inSt || wait != b->inWait) { b->inSt = st; b->inWait = wait; moved = 1; }
    if (moved) { HeroView v; hero_view(b, &v); if (v.sig != b->view.sig) { b->heroPhase = HP_LATER_WAIT; b->laterAt = now + 0.06; } } /* better data after it showed: one more fade */
    else if (st == 3) img_get(b->inLogo, 520, 175, NULL); /* still on its way: asked as the view asks */
    return; }
  if (b->heroPhase == HP_LATER_WAIT && now >= b->laterAt) { b->heroPhase = HP_LATER_OUT; b->putAt = now + fade_out(b) + 0.02; b->fadeHold = 0; tween_to(&b->heroA, 0, fade_out(b), EASE_CSS_EASEIN); return; }
  if (b->heroPhase == HP_LATER_OUT && now >= b->putAt) { b->heroPhase = HP_IDLE; hero_put(b); }
}
/* the logo fitted in its box (never larger than it was drawn at: 520x175) */
static int logo_fit(const char *u, float maxW, float maxH, float *w, float *h, GLuint *t) {
  float asp = 0; *t = u[0] ? img_get(u, 520, 175, &asp) : 0; if (!*t || asp <= 0) return 0;
  float W = 520, H = W / asp; if (H > 175) { H = 175; W = H * asp; }
  if (W > maxW) { W = maxW; H = W / asp; } if (H > maxH) { H = maxH; W = H * asp; }
  *w = W; *h = H; return 1;
}
/* a logo by its area, not one box: a wide one and a squarer one look the same weight (a squarer one, held to one
   height, came out small); within maxW x maxH */
static int logo_fit_area(const char *u, float area, float maxW, float maxH, float *w, float *h, GLuint *t) {
  float asp = 0; *t = u[0] ? img_get(u, 520, 175, &asp) : 0; if (!*t || asp <= 0) return 0;
  float W = sqrtf(area * asp), H = W / asp; if (W > maxW) { W = maxW; H = W / asp; } if (H > maxH) { H = maxH; W = H * asp; }
  *w = W; *h = H; return 1;
}
/* Discover's own face: everything centred over the picture; with the spotlight up a small accent label above the
   title, the dots under it, a soft dark glow behind the words and the rows lowered and dimmed */
static uint32_t acc_light(void) { return col_mix(ACC, 0xffffffffu, 0.2f); }
static HeroLay *hero_lay(Board *b) {
  HeroLay *l = &b->lay; HeroView *v = &b->view;
  int st = b->kind == 0 ? style_shown() : 0;
  if (l->ver == b->viewVer && l->lg == i18n_gen() && l->spot == b->heroSpot && l->st == st) return l;
  l->ver = b->viewVer; l->lg = i18n_gen(); l->spot = b->heroSpot; l->st = st;
  l->discName = text_wrap_count(v->name, 1700, 1, 58, 800, -1.6f);
  l->discDesc = v->desc[0] ? text_wrap_count(v->desc, 1500, 2, DD_PX, 400, 0) : 0; /* (wide: the spotlight spans the screen) */
  l->homeName = text_wrap_count(v->name, HERO_W, 2, 76, 800, -1.6f);
  l->lyName = st == LY_CINEMA ? text_wrap_count(v->name, 720, 2, 80, 800, -1.6f) : 1; /* (Cinema: the name in two lines at most; Unfold one) */
  meta_prep(&l->mp, v->metaLine, NULL, v->metaName, META_PX);
  if (st) meta_prep(&l->mpL, v->metaLine, NULL, v->metaName, st == LY_UNFOLD ? 24 : 28);
  return l;
}
/* the spotlight's label, upper-cased once per language */
static const char *trending_up(void) { static char eye[64]; static unsigned lg; if (lg != i18n_gen()) { lg = i18n_gen(); snprintf(eye, sizeof eye, "%s", T("Trending now")); text_upper(eye, sizeof eye); } return eye; }
/* the title's name and its text art, crossfading: the name (the art late, or none) fades in from where it begins to
   show, and once the art comes it fades in over the name as the name goes. Never a pop (k: 0 Home, 1 Discover) */
static struct { char id[SB_ID]; double nameAt, logoAt; } HX[2];
static float hx_k(double t0, double d) { if (t0 <= 0) return 0; float x = (float)((app_now() - t0) / d); x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
static void hx_step(int k, const char *id, int logo, int nameShows, float *la, float *na) {
  if (strcmp(HX[k].id, id)) { snprintf(HX[k].id, sizeof HX[k].id, "%s", id); HX[k].nameAt = HX[k].logoAt = 0; }
  if (logo && !HX[k].logoAt) HX[k].logoAt = app_now(); if (!logo && nameShows && !HX[k].nameAt) HX[k].nameAt = app_now();
  float lk = logo ? hx_k(HX[k].logoAt, 0.3) : 0, nk = hx_k(HX[k].nameAt, 0.25);
  *la = lk; *na = logo ? nk * (1 - lk) : nk; }
static void hero_draw_disc(Board *b, float a, float ta, float ma) {
  int spot = b->heroSpot; float titlePx = 58, cx = SB_W / 2;
  /* the space it has: from under "Trending now" (or the bar, for the selected poster's face) down to just above the strip;
     the logo takes what the line and the words leave (as large as that allows, by its area), and the block sits in the
     middle of it: no band left empty above or below */
  HeroView *v = &b->view; HeroLay *hl = hero_lay(b); int dl = hl->discDesc;
  float metaH = text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34, textH = 16 + metaH + (dl ? 10 + dl * DD_LH : 0);
  float top = spot ? TREND_Y + text_line_height(22) + 22 : TREND_Y, bot = spot ? ROWS_TOP - 30 : ROWS_TOP - 10, avail = bot - top - textH;
  float maxLogoH = avail < 90 ? 90 : avail > 210 ? 210 : avail;
  float lw = 0, lh = 0, headH; GLuint lt = 0; int drewLogo = logo_fit_area(v->logo, 100000, 760, maxLogoH, &lw, &lh, &lt);
  if (drewLogo) headH = lh; else headH = hl->discName * titlePx * 1.04f;
  float bodyH = headH + textH, y = top + (bot - top - bodyH) / 2; if (y + bodyH > bot) y = bot - bodyH; /* (centred in its space; never over the strip) */
  if (spot) { /* the spotlight's label, where it always was (nothing under it moves): a little bigger and brighter than before,
       an accent dot before it; it comes in and goes with the title's logo */
    static float tw; static unsigned lg; if (lg != i18n_gen() || tw <= 0) { lg = i18n_gen(); tw = text_width(trending_up(), 25, 800, 5.0f); }
    float ty = TREND_Y, l22 = text_line_height(22), ly = ty + (l22 - text_line_height(25)) / 2; int rtl = app_rtl(); (void)l22; /* (a fixed spot just under the bar: it never moves with the titles) */
    static int shown; static double inAt; /* it comes in once with the title's logo, then stays put while the titles change (only its dot's colour follows them, as the page dots do) */
    float sa = b->spotA.v; /* (the spotlight itself showing: the hero's own fade between titles does not touch it) */
    if (sa < 0.01f) shown = 0; else if (!shown && a * ta * b->logoIn.v > 0.5f) { shown = 1; inAt = app_now(); }
    float ke = shown ? ease_apply(EASE_OUT, clampf((float)((app_now() - inAt) / 0.45), 0, 1)) : 0, la = sa * ke;
    if (la > 0.002f) { gfx_opacity_push(la); gfx_offset_push(0, 12 * (1 - ke)); text_draw(trending_up(), cx + 9, ly, 25, 800, WHITE_A(236), 5.0f, 0, ALIGN_CENTER); gfx_circle(rtl ? cx + 9 + tw / 2 + 16 : cx + 9 - tw / 2 - 16, ly + text_line_height(25) / 2, 5, acc_light() | 0xff000000u); gfx_offset_pop(); gfx_opacity_pop(); } /* (once there are picks For you's line of posters takes this place: fy_draw) */
    }
  gfx_offset_push(0, 0); /* (a spotlight move only fades: the next title fades in where it stands, nothing slides) */
  gfx_opacity_push(a * ta);
  { float la, na; hx_step(1, b->hero.id, drewLogo, !v->wait, &la, &na); char sk[80]; snprintf(sk, sizeof sk, "logo:%s", b->hero.id);
    if (na > 0.003f) { float ny = drewLogo ? y + lh / 2 - titlePx * 1.04f / 2 : y; gfx_opacity_push(na); if (drewLogo) text_draw_wrapped(v->name, cx, ny, 1700, 1, (int)titlePx, 800, WHITE_A(255), -1.6f, ALIGN_CENTER, titlePx * 1.04f); else sx_text_wrapped(sk, v->name, cx, ny, 1700, 1, (int)titlePx, 800, WHITE_A(255), -1.6f, ALIGN_CENTER, titlePx * 1.04f); gfx_opacity_pop(); }
    if (drewLogo) sx_image(sk, lt, cx - lw / 2, y, lw, lh, 0, WHITE_A((int)(255 * b->logoIn.v * la)), 0, 0, 1, 1); } /* the name as text art moves across like a logo */
  gfx_opacity_pop(); gfx_opacity_push(a * ma);
  y += headH + 16; meta_draw_p(&hl->mp, cx, y, WHITE_A(255), ALIGN_CENTER); y += metaH;
  if (dl) text_draw_wrapped(v->desc, cx, y + 10, 1500, 2, DD_PX, 400, WHITE_A(204), 0, ALIGN_CENTER, DD_LH);
  gfx_opacity_pop(); gfx_offset_pop();
}
static void dots_draw(Board *b) {
  float da = b->dotsA.v; if (da <= 0.001f || !b->nfeat) return;
  int n = b->nfeat, f = !topNav.active, ci = b->featIdx % n, rtl = app_rtl(); float tot = 0; for (int i = 0; i < n; i++) tot += b->dotW[i].v + 10;
  float x = SB_W / 2 - tot / 2 + 5, y = ROWS_TOP - 16; /* (just above the pills) */ uint32_t al = acc_light();
  static Tween ds; tween_to(&ds, spotOn(b) && f ? 1 : 0, 0.3f, EASE_CSS_EASEOUT); tween_tick(&ds, app_dt()); /* the spotlight focused: its current dot taller (and wider, by its width's own glide) */
  /* its timer: how far it is to moving on by itself (shown while it runs; a press starts it again) */
  float p = b->featAt > 0 && spotOn(b) && f ? clampf((float)((app_now() - b->featArmAt) / (b->featAt - b->featArmAt)), 0, 1) : -1;
  static Tween ta; tween_to(&ta, p >= 0 ? 1 : 0, 0.25f, EASE_CSS_EASE); tween_tick(&ta, app_dt()); static float lastP = 1; if (p >= 0) lastP = p;
  gfx_opacity_push(da);
  for (int i = 0; i < n; i++) { int c = i == ci; float w = b->dotW[i].v, h = c ? 10 + 6 * ds.v : 10, dy = y - (h - 10) / 2, dx = rtl ? SB_W - x - w : x;
    if (!c) { gfx_rrect(dx, dy, w, h, h / 2, f ? WHITE_A(107) : WHITE_A(71)); x += w + 10; continue; }
    float tk = ta.v; /* the current one: a quiet track with its fill growing along it, or (no timer) all lit */
    if (tk < 0.999f) gfx_rrect(dx, dy, w, h, h / 2, col_alpha(f ? al : WHITE_A(179), 1 - tk));
    if (tk > 0.001f) { float fw = w * lastP; gfx_opacity_push(tk); gfx_rrect(dx, dy, w, h, h / 2, WHITE_A(64));
      if (fw > 0.5f) { gfx_clip_push(rtl ? dx + w - fw : dx, dy - 1, fw, h + 2); gfx_rrect(dx, dy, w, h, h / 2, al | 0xff000000u); gfx_clip_pop(); } /* (the lit part cut from the whole dot: its ends stay round) */
      gfx_opacity_pop(); }
    x += w + 10; }
  gfx_opacity_pop();
}
/* the glow behind the spotlight's words: an ellipse filling its box, .62 at the centre, .34 at 55%, nothing at the edge */
static GLuint scrim_tex(void) {
  static GLuint t; if (t) return t; const int N = 64; unsigned char px[64 * 64];
  for (int y = 0; y < N; y++) for (int x = 0; x < N; x++) { float dx = (x + .5f) / N * 2 - 1, dy = (y + .5f) / N * 2 - 1, d = sqrtf(dx * dx + dy * dy);
    float a = d < .55f ? .62f - (.62f - .34f) * d / .55f : d < 1 ? .34f * (1 - (d - .55f) / .45f) : 0; px[y * N + x] = (unsigned char)(a * 255 + .5f); }
  t = gfx_tex_create(px, N, N, 1, 1); return t;
}
/* the channel preview's box: Classic its own size; Cinema on the right, above the words' foot; Unfold the unit's art */
static float ci_base(void) { return CI_FOOT - (CI_H + 22) * home_cardk(home_ka()); } /* Cinema: the shelf title's baseline (786 at 100%; a bigger Home lifts the shelf and the words with it) */
static int uf_art_rect(Board *b, float *x, float *y, float *w, float *h);
static int lpk_box(Board *b, float *x, float *y, float *w, float *h) { int st = b->kind == 0 ? style_shown() : 0, rtl = app_rtl(); *w = LPK_W; *h = LPK_H; *y = LPK_Y;
  if (st == LY_UNFOLD) return uf_art_rect(b, x, y, w, h);
  if (st == LY_CINEMA) { *y = 120; *h = ci_base() - 90 - *y; if (*h < 120) return 0; if (*h > LPK_H) *h = LPK_H; *w = *h * LPK_W / LPK_H; }
  { float m = st == LY_CINEMA ? 84 : 64; *x = rtl ? m : SB_W - m - *w; } return 1; } /* (Cinema: room left at the edge for its dots) */
/* a live title: the channels' wall behind the hero (Classic and Cinema; faded in and out on its own), the focused
   channel's preview in its box (its own fade, never the hero's), the focused one's logo in it while it comes */
static float hlLk, hlBxa; static Item hlLast; static double hlT;
static void hero_chan(Board *b, int st) {
  double now = app_now(); float dt = hlT > 0 ? (float)(now - hlT) : 0; hlT = now; if (dt > 0.1f) dt = 0.1f;
  { const Item *f = cur() == b ? focused_of(b) : NULL; /* a channel's hero up: its preview plays in the box */
    if (app_idle() < 60 && f && live_type(f->type) && strcmp(f->id, LIVE_ALL_ID) && !topNav.active && !app_overlay && !saver_on()) /* (the focused channel, its hero or not: back from the player it plays on) */ { float bx, by, bw, bh; if (lpk_box(b, &bx, &by, &bw, &bh)) lpk_want(f, bx, by, bw, bh); } }
  int live = b->heroSet && live_type(b->view.type); /* (the title shown) */ hlLk += ((float)live - hlLk) * fminf(1, dt * 5); { float wk = hlLk * hs_k(); if (st <= LY_CINEMA && wk > 0.003f) livewall_hero(wk); } /* (the flat layouts: none) */
  { const Item *f = cur() == b && !topNav.active ? focused_of(b) : NULL; int ch = f && live_type(f->type) && strcmp(f->id, LIVE_ALL_ID);
    if (ch) hlLast = *f; hlBxa += ((ch ? 1.f : 0.f) - hlBxa) * fminf(1, dt * 6); } }
static void hero_live_box(Board *b, float r) { /* (over the wall; Unfold: in its unit's art) */
  if (hlBxa > 0.003f && hlLast.id[0]) { char lu[512]; sb_logo_of(&hlLast, lu, sizeof lu); float bx, by, bw, bh; if (lpk_box(b, &bx, &by, &bw, &bh)) lpk_draw(hlLast.id, lu, bx, by, bw, bh, r > 0 ? r : bw < LPK_W ? 20 : 28, hlBxa * hs_k(), RGB(22, 20, 30), RGB(12, 11, 17)); } }
/* a picture cover-cropped into a box (slide: where along a wider picture the box looks, 0 left .. 1 right; a taller one
   is cut a little above its middle: faces sit high) */
static void art_cover(GLuint t, float asp, float x, float y, float w, float h, float r, float slide, uint32_t tint) {
  float ba = w / h, u0 = 0, v0 = 0, u1 = 1, v1 = 1; if (asp <= 0 || h <= 0) return;
  if (asp > ba) { float q = ba / asp; u0 = (1 - q) * slide; u1 = u0 + q; } else { float q = asp / ba; v0 = (1 - q) * 0.3f; v1 = v0 + q; }
  gfx_image(t, x, y, w, h, r, tint, u0, v0, u1, v1); }
/* a picture that changes with the title: the new one fades in over the old (0.3 s; Unfold's unit 0.12 s) once it is in,
   the old one staying until then (a backdrop at the size the backdrop asks for it: one picture for both) */
typedef struct { char url[512], old[512]; double at; } ArtX;
static float artxZoom; /* (the next artx_draw's new picture settles from that much larger: Unfold's unit) */
static int artx_draw(ArtX *A, const char *url, float x, float y, float w, float h, float r, float slide, float a, float dur) {
  int fresh = 0; if (strcmp(url, A->url)) { fresh = artxZoom > 0 && !A->url[0] && !A->old[0]; if (A->url[0] && (!A->at || app_now() - A->at > dur * 0.5)) snprintf(A->old, sizeof A->old, "%s", A->url); snprintf(A->url, sizeof A->url, "%s", url); A->at = 0; } /* (one hardly in yet: the old stays the one under) */
  float asp = 0, ao = 0; GLuint tn = A->url[0] ? img_get(A->url, 1280, 720, &asp) : 0; if ((tn || !A->url[0]) && !A->at) A->at = app_now() - (fresh && tn ? dur : 0); /* (none now: the old one fades away. Unfold's unit opening on a picture already in: there from its first frame, the unit itself fading in over its card; never its poster first and the picture a few frames later) */
  float k = A->at ? clampf((float)((app_now() - A->at) / dur), 0, 1) : 0; int drew = 0;
  if (k < 1 && A->old[0]) { GLuint to = img_get(A->old, 1280, 720, &ao); if (to) { art_cover(to, ao, x, y, w, h, r, slide, WHITE_A((int)(255 * a))); drew = 1; } }
  if (tn && k > 0) { float z = drew && artxZoom > 0 ? 1 + artxZoom * (1 - k) * (1 - k) : 1; if (z != 1) gfx_scale_push(z, z, x + w / 2, y + h / 2); /* (over the one it replaces: it settles into place as it comes) */
    art_cover(tn, asp, x, y, w, h, r, slide, WHITE_A((int)(255 * a * (drew || artxZoom > 0 ? k : 1)))); if (z != 1) gfx_scale_pop(); drew = 1; } /* (Unfold's unit: always a fade, over its poster or its panel) */
  if (k >= 1) A->old[0] = 0; return drew || (A->url[0] && !tn && !img_failed(A->url)); } /* (0: no picture at all, nor one coming) */
/* the title's head (its logo, or its name while the logo is late or when it has none) standing on bot at x, within
   maxW x maxH (px: the name's size, lines at most n); returns its top */
static float head_draw(Board *b, float x, float bot, float maxW, float maxH, int px, int n, float a) {
  HeroView *v = &b->view; HeroLay *hl = hero_lay(b); int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float lw, lh; GLuint lt;
  int has = logo_fit(v->logo, maxW, maxH, &lw, &lh, &lt), nl = hl->lyName < n ? hl->lyName : n; if (nl < 1) nl = 1; float la, na, lhN = px * 1.04f; hx_step(0, v->id, has, !v->wait, &la, &na);
  float top = has ? bot - lh : bot - nl * lhN; gfx_opacity_push(a);
  if (na > 0.003f) { gfx_opacity_push(na); if (has) text_draw_wrapped(v->name, x, bot - nl * lhN, maxW, n, px, 800, WHITE_A(255), -1.6f, al, lhN); else sx_text_wrapped(hero_key(b), v->name, x, bot - nl * lhN, maxW, n, px, 800, WHITE_A(255), -1.6f, al, lhN); gfx_opacity_pop(); }
  if (has) { char sk[80]; snprintf(sk, sizeof sk, "logo:%s", v->id); sx_image(sk, lt, rtl ? x - lw : x, top, lw, lh, 0, WHITE_A((int)(255 * b->logoIn.v * la)), 0, 0, 1, 1); }
  gfx_opacity_pop(); return top; }
static float head_h(Board *b, float maxW, float maxH, int px) { float lw, lh; GLuint lt; if (logo_fit(b->view.logo, maxW, maxH, &lw, &lh, &lt)) return lh; int n = hero_lay(b)->lyName; return (n < 1 ? 1 : n) * px * 1.04f; } /* (the head's height: what stands over it keeps clear of it) */
/* a channel's state (LIVE once a stream of it works, Off air when none does) at (x, y); its width */
/* where a channel comes from: its catalog's name, without a trailing "· tv" / "· channel" ("" when unknown) */
static const char *chan_cat(const char *id, char *cb, size_t cap) { const char *cat = live_catalog_of(id); cb[0] = 0; if (!cat) return cb; snprintf(cb, cap, "%s", cat); char *d = strrchr(cb, '\xc2'); size_t n;
  if (d && (!strcmp(d, "\xc2\xb7 tv") || !strcmp(d, "\xc2\xb7 channel"))) { *d = 0; n = strlen(cb); while (n && cb[n - 1] == ' ') cb[--n] = 0; } return cb; }
static float chan_mark(const HeroView *v, float x, float y, float sc, int row, uint32_t under) { int rtl = app_rtl();
  static float k3[3]; static char kid[SB_ID]; if (strcmp(kid, v->id)) { snprintf(kid, sizeof kid, "%s", v->id); k3[0] = k3[1] = k3[2] = 0; }
  if (!strcmp(v->id, LIVE_ALL_ID)) { static float lw; static unsigned lg; if (!lw || lg != i18n_gen()) { lg = i18n_gen(); lw = text_width(T("LIVE"), 24 * sc, 800, 1.5f); } /* (All channels: LIVE, red) */
    float cw = lw + 30 * sc, ch = 38 * sc, cx = rtl ? x - cw : x; gfx_rrect(cx, y, cw, ch, 8 * sc, RGB(0xd8, 0x32, 0x3c)); text_draw(T("LIVE"), cx + 15 * sc, y + ch / 2 - text_line_height((int)(24 * sc)) / 2.0f, (int)(24 * sc), 800, WHITE_A(255), 1.5f, 0, ALIGN_LEFT); return cw; }
  { const char *ids[1] = { v->id }, *tys[1] = { v->type }; live_probe_visible(ids, tys, 1); } return live_mark(x, y, sc, rtl, k3, live_reach(v->id), row, under); }
/* the line under a title in the layouts: an episode's number and time left, a channel's place in the row, else its facts */
static float facts_draw(Board *b, const MetaParts *mp, float x, float y, int px, uint32_t c, float maxW, int ep) { /* its width */
  const Item *it = &b->viewIt; int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; char t[160] = "";
  if (live_type(b->view.type) || !strcmp(b->view.id, LIVE_ALL_ID)) { if (b->vN > 0) snprintf(t, sizeof t, "%s  \xc2\xb7  %d / %d", T("Live TV"), b->vCol, b->vN); else snprintf(t, sizeof t, "%s", T("Live TV")); }
  else if (ep && (it->cw || it->airAt > 0) && (b->vEp[0] || b->vLeft[0])) snprintf(t, sizeof t, "%s%s%s", b->vEp, b->vEp[0] && b->vLeft[0] ? "  \xc2\xb7  " : "", b->vLeft);
  if (t[0]) { text_draw(t, x, y, px, 500, c, 0, maxW, al); float tw = text_width(t, px, 500, 0); return tw < maxW ? tw : maxW; } return meta_draw_p(mp, x, y, c, al); }
/* Play from Home (a proposal, shown with SB_PLAYLINE=1): one line under a title's words saying what the Play key starts
   (best stream on: Resume and the time left, Next and the episode, Play; off: Choose a stream), a disc in the accent with
   the play mark before it. Returns its height */
int best_on(void);
int play_home_on(void) { return !home_rows_only() && best_on() && !strcmp(store_get("playFromHome", "false"), "true"); } /* (a rows-only face: not offered, a value synced from LG not applied) */ /* Settings, Playback: Play from Home, under the best stream (only with it) */
int app_ok_plays(const Item *it);
/* the pill shows where OK plays: Play from Home on, any title or channel; off, only the cards OK already plays from
   (Continue Watching, a channel), so it always says what OK does. Never All channels */
static int play_pill(Board *b) { const Item *it = &b->viewIt; if (!strcmp(b->view.id, LIVE_ALL_ID)) return 0; return play_home_on() || app_ok_plays(it); }
static float play_h(int px) { return px * 2.0f; } /* the button's height */
/* the button: a white pill, the play mark and Play or Resume in it, dark; beside it, quieter, the hint that holding OK opens the title's page. y its top */
static float play_line_at(const Item *it, float x, float y, int px, float a, int al);
static float play_line(Board *b, const Item *it, float x, float y, int px, float a, int al) { if (a <= 0.003f || !play_pill(b)) return 0; return play_line_at(it, x, y, px, a, al); }
static float play_line_at(const Item *it, float x, float y, int px, float a, int al) { /* (the pill itself, wherever it shows: Home, and the guide's picture of it) */
  if (a <= 0.003f) return 0; int rtl = al == ALIGN_RIGHT, best = 1, res = it->cw && it->progress > 0 && !live_type(it->type); /* (white always: where it shows, OK plays) */
  const char *lb = T(res ? "Resume" : "Play"); /* (only these two in it; best stream off: the same word, the pill quiet) */
  float h = play_h(px), pad = px * 1.0f, ic = px * 0.66f, gap = px * 0.42f, lw = text_width(lb, px, 700, 0), w = pad + ic + gap + lw + pad * 1.1f, X = rtl ? x - w : x, cy = y + h / 2, ty = cy - text_line_height(px) / 2.0f;
  uint32_t fg = best ? RGBA(18, 17, 26, 255) : WHITE_A(250);
  gfx_opacity_push(a); gfx_rrect(X, y, w, h, h / 2, best ? WHITE_A(245) : WHITE_A(64)); /* (best stream off: the same pill, quiet) */
  float ix = rtl ? X + w - pad - ic : X + pad; icon_draw("play", ix, cy - ic / 2, ic, fg);
  text_draw(lb, rtl ? ix - gap : ix + ic + gap, ty, px, 700, fg, 0, 0, al);
  key_hint_s(rtl ? X - 26 : X + w + 26, cy, K_OK, T(play_home_on() ? "Hold for details" : "Hold for more"), WHITE_A(170), rtl, px / 26.0f); /* (beside it: a long hold opens the title's page) */
  gfx_opacity_pop(); return h; }
static void progress_draw(float x, float y, float w, float p, float a) { if (p <= 0) return; if (p > 1) p = 1; int rtl = app_rtl();
  gfx_rrect(rtl ? x - w : x, y, w, 6, 3, WHITE_A((int)(77 * a))); float pw = w * p; if (pw >= 1) gfx_rrect(rtl ? x - pw : x, y, pw, 6, 3, col_alpha(col_mix(ACC, 0xffffffffu, 0.2f), a)); } /* (its watched part in the accent, as the cards' lines) */
/* Cinema's words: low on the left, ending 56 above the shelf's title (y 730): the logo (620x150 at most), the facts, then
   up to three lines of description (a resumed title: two and its progress), fitted at a word or a sentence (desc_fit),
   the block standing on y 730 and growing upward with them. The trailer: the description goes, the logo and facts stay */
static void ci_info(Board *b, float a, float ta, float ma) {
  HeroView *v = &b->view; HeroLay *hl = hero_lay(b); const Item *it = &b->viewIt; int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float x = rtl ? SB_W - 48 : 48, W = 720;
  int chan = live_type(v->type), all = !strcmp(v->id, LIVE_ALL_ID), resume = it->cw && it->progress > 0, dn = 0, dpx = 24; float dw = W, dlh = 30; const char *dd = !chan && !all ? v->desc : ""; ci_desc_fit(dd, &dpx, &dw, &dlh, &dn);
  float plH = play_pill(b) ? play_h(26) + 30 : 0, bot = ci_base() - 56, blk = dn * dlh + plH + (resume && !plH ? 20 : 0), dTop = bot - (blk > 30 ? blk : 30), fBase = dTop - 14, hBot = fBase - BL(28) - 28;
  gfx_opacity_push(a);
  float top; if (all) { gfx_opacity_push(ta); top = hBot - 112; livewall_word(x, top, 112, W, al); gfx_opacity_pop(); }
  else if (chan) { int nl = text_wrap_count(v->name, W, 2, 80, 800, -1.6f); if (nl < 1) nl = 1; top = hBot - nl * 80 * 1.04f; gfx_opacity_push(ta); text_draw_wrapped(v->name, x, top, W, 2, 80, 800, WHITE_A(255), -1.6f, al, 80 * 1.04f); gfx_opacity_pop(); } /* (a channel: its name is its logo) */
  else top = head_draw(b, x, hBot, 620, 150, 80, 2, ta);
  if (chan || all) { gfx_opacity_push(ta); chan_mark(v, x, top - 22 - 36, 1.0f, 0, 0); gfx_opacity_pop(); } /* (LIVE over the name) */
  gfx_opacity_push(ta); { float fy = fBase - BL(28), fw = facts_draw(b, &hl->mpL, x, fy, 28, WHITE_A(217), resume && plH ? W - 300 : W, 1);
    if (resume && plH) progress_draw(rtl ? x - fw - 28 : x + fw + 28, fy + text_line_height(28) / 2.0f - 3, 240, it->progress, 1); } gfx_opacity_pop(); /* (Play from Home on: a resumed title's line after its time left, on the same line, leaving the pill its room) */
  gfx_opacity_push(ma);
  if (dn) text_draw_wrapped(dd, x, dTop, dw, dn, dpx, 400, WHITE_A(232), 0, al, dlh); /* (whole: ci_desc_fit) */
  if (plH > 0) { gfx_opacity_pop(); play_line(b, it, x, bot - play_h(26), 26, ta, al); gfx_opacity_push(ma); } /* the pill and its hint under the description, always at the same place: their foot on the block's (the trailer: they stay with the title) */
  if (resume && !plH) progress_draw(x, dTop + dn * dlh + 14, 360, it->progress, 1); /* (Play from Home off: under the description, as it always was) */
  gfx_opacity_pop(); gfx_opacity_pop(); }
static void hero_draw(Board *b) {
  float melt = btr_melt(), ta = 1 - (b->kind == 1 ? 0.81f : 0.22f) * melt, ma = 1 - 0.9f * melt; /* the trailer: the title stays at .78 (Discover's big one goes with the rows), the rest .1 */
  if (b->kind == 1 && b->spotA.v > 0.001f) gfx_alpha_tex(scrim_tex(), 110, 96, SB_W - 220, 400 + b->spotY.v, RGBA(12, 11, 17, (int)(255 * b->spotA.v))); /* painted once, one quad */
  if (b->kind == 1) { dots_draw(b); fy_draw(b); } /* (For you's line of posters, when there are picks) */
  if (b->kind == 0) { static int pw; int po = player_open(); if (pw && !po && cur() == b) hero_soon(b, 0); pw = po; } /* back from the player: the hero and the backdrop are the focused card's again (never the channel that played) */
  int st = b->kind == 0 ? style_shown() : 0;
  if (b->kind == 0) { hero_chan(b, st); if (st <= LY_CINEMA) hero_live_box(b, 0); } /* (the box over the wall) */
  /* first launch: the hero rises 18 px and fades in (no delay) */
  float rv = app_reveal_x(0, 0.5f), ry = 18 * (1 - ease_apply(EASE_WEB, rv)), ra = ease_apply(EASE_CSS_EASE, app_reveal_x(0, 0.45f));
  if (st == LY_UNFOLD) return; /* (Unfold: the words are in the focused card's unit) */
  if (!b->heroSet) return; float a = b->heroA.v; if (a <= 0.001f && !(b->kind == 1 && b->heroSpot)) return;
  if (b->kind == 1) { float fu = 1 - FY.up.v; if (fu <= 0.003f) return; /* (For you's line is there: the selected poster's face only in the grid) */ gfx_opacity_push(ra * fu); gfx_offset_push(0, ry); hero_draw_disc(b, a, ta, ma); gfx_offset_pop(); gfx_opacity_pop(); return; }
  a *= hs_k(); /* (the layout changing: the hero dips out and comes back in its new face) */
  if (a <= 0.001f) return;
  if (st == LY_CINEMA) { gfx_offset_push(0, ry); ci_info(b, a * ra, ta, ma); gfx_offset_pop(); return; }
  gfx_opacity_push(a * ra); gfx_offset_push(0, ry);
  int rtl = app_rtl(); float x = rtl ? SB_W - HERO_X : HERO_X, y = HERO_Y + 14; /* (Home's Classic hero: a little further from the top bar's pills, its three lines still fit above the rows) */ int align = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  /* Classic: from under the top bar's pills down */
  float nameW = HERO_W; int namePx = 76, nameN = 2;
  HeroView *v = &b->view; HeroLay *hl = hero_lay(b); float lw, lh; GLuint lt;
  if (!strcmp(v->id, LIVE_ALL_ID)) { /* All channels: LIVE and what is in it, its wordmark, a line under */
    int tot = 0, nc = live_catalogs(); for (int c = 0; c < nc; c++) { int n = live_catalog(c, NULL, NULL); if (n > 0) tot += n; }
    /* over the words: LIVE with its breathing dot, then what is in it */
    static float lw; static unsigned lg; if (!lw || lg != i18n_gen()) { lg = i18n_gen(); lw = text_width(T("LIVE"), 24, 800, 4.0f); }
    float lh = text_line_height(24), pu = 0.5f + 0.5f * sinf((float)app_now() * 3.0f), dx = rtl ? x - 8 : x + 8;
    gfx_circle(dx, y + lh / 2, 8 + 7 * pu, RGBA(0xff, 0x3b, 0x3b, (int)(70 * (1 - pu)))); gfx_circle(dx, y + lh / 2, 8, RGB(0xff, 0x3b, 0x3b));
    float lx = rtl ? x - 30 : x + 30; text_draw(T("LIVE"), lx, y, 24, 800, WHITE_A(255), 4.0f, 0, align);
    char nb[16], cb[16], line[160]; snprintf(nb, sizeof nb, "%d", tot); snprintf(cb, sizeof cb, "%d", nc);
    snprintf(line, sizeof line, "%s  ·  %s", T1("{n} channels", "n", nb), nc == 1 ? T("1 catalog") : T1("{n} catalogs", "n", cb));
    { static XLine xl; static WlSlot ws; static unsigned gen; static int had; if (had && !tot) gen++; had = tot > 0; /* (a light line over "Loading channels…" while they come, core/waitlines; the count crossfades in) */
      xline_draw_w(&xl, tot ? line : xline_wait(&ws, gen, T("Loading channels…"), 1, WL_LIVE, WL_ACT_NONE, 0), rtl ? lx - lw - 22 : lx + lw + 22, y + lh / 2 - text_line_height(26) / 2, 26, 500, 0.5f, WHITE_A(190), nameW, align); }
    y += lh + 14;
    y += livewall_word(x, y, 112, nameW, align) + 18;
    if (y + DESC_LH <= rows_top(b) - 10) text_draw(T("All your live add-ons, in one place."), x, y, DESC_PX, 400, WHITE_A(204), 0, nameW, align);
    gfx_offset_pop(); gfx_opacity_pop(); return; }
  int chan = live_type(v->type); float metaH = text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34, logoMaxH = CL_ART, artTop = y; /* (the art's box: its foot fixed, whatever the title) */
  if (!chan && hl->homeName > 1) namePx = 56; /* (a name on two lines: smaller, so it keeps to the box) */
  gfx_opacity_push(ta);
  { int hasLogo = logo_fit(v->logo, 480, logoMaxH, &lw, &lh, &lt); float la, na; hx_step(0, v->id, hasLogo, !v->wait, &la, &na); /* (the name and the art crossfade: hx_step) */
    float ny = chan ? y : artTop + CL_ART - (hl->homeName > 1 ? 2 : 1) * namePx * 1.04f; /* (bottom of the box: a title's name and art stand on its foot) */
    if (hasLogo) { if (na > 0.003f) { gfx_opacity_push(na); text_draw_wrapped(v->name, x, ny, nameW, nameN, namePx, 800, WHITE_A(255), -1.6f, align, namePx * 1.04f); gfx_opacity_pop(); }
      float ly = chan ? y : artTop + CL_ART - lh; char sk[80]; snprintf(sk, sizeof sk, "logo:%s", v->id); sx_image(sk, lt, rtl ? x - lw : x, ly, lw, lh, 0, WHITE_A((int)(255 * b->logoIn.v * la)), 0, 0, 1, 1); y = chan ? y + lh : artTop + CL_ART; } /* a little smaller: the rows get room */
    else { int lines; if (v->wait) lines = hl->homeName; else { gfx_opacity_push(na); lines = sx_text_wrapped(hero_key(b), v->name, x, ny, nameW, nameN, namePx, 800, WHITE_A(255), -1.6f, align, namePx * 1.04f); gfx_opacity_pop(); } y = chan ? y + lines * namePx * 1.04f : artTop + CL_ART; } } /* text art on its way: the name waits unseen, then fades in */
  gfx_opacity_pop(); gfx_opacity_push(ma);
  if (chan) { /* a channel: its logo and its state under it (live_mark: LIVE once a stream of it works, Off air when none does), nothing else */
    static float k3[3]; static char kid[SB_ID]; if (strcmp(kid, v->id)) { snprintf(kid, sizeof kid, "%s", v->id); k3[0] = k3[1] = k3[2] = 0; } /* each channel's mark from nothing: it fades in once its own try says, never the last one's */
    { const char *ids[1] = { v->id }, *tys[1] = { v->type }; live_probe_visible(ids, tys, 1); } /* (tried now, not only once its preview starts) */
    y += 28; float cw = live_mark(x, y, 1.28f, rtl, k3, live_reach(v->id), 0, 0), ch = 36 * 1.28f, cx0 = rtl ? x - cw : x;
    char cb[96]; chan_cat(v->id, cb, sizeof cb); /* where it comes from, quietly, beside it (its catalog's name, not its type) */
    if (cb[0]) text_draw(cb, rtl ? cx0 - 22 : cx0 + cw + 22, y + ch / 2 - text_line_height(26) / 2, 26, 500, WHITE_A(175), 0.3f, nameW - cw - 22, align);
    gfx_opacity_pop(); play_line(b, &b->viewIt, x, rows_top(b) - 18 - play_h(26), 26, ta, align); gfx_opacity_push(ma); /* (OK plays it: the pill in its one place, as for a title) */
    gfx_opacity_pop(); gfx_offset_pop(); gfx_opacity_pop(); return; } /* (the box is drawn on its own, above) */
  /* the pill: always in one place, just over the rows at the hero's edge, whatever the title's logo, line or words (it
     never moves as the focus moves); the description takes the lines left above it */
  int pl = play_pill(b); float pTop = rows_top(b) - 18 - play_h(26);
  y += 20; meta_draw_p(&hl->mp, x, y, WHITE_A(255), align); y += metaH;
  y += 12; { int px, n; float lh2; const char *dt; cl_desc_fit(v->desc, cl_desc_room(b), &px, &lh2, &n, &dt); if (n > 0) text_draw_wrapped(dt, x, y, nameW, n, px, 400, WHITE_A(204), 0, align, lh2); } /* (whole, as large as it fits above the pill) */ /* (Classic: as many lines as fit above the pill) */
  if (pl) { gfx_opacity_pop(); play_line(b, &b->viewIt, x, pTop, 26, ta, align); gfx_opacity_push(ma); }
  gfx_opacity_pop();
  gfx_offset_pop(); gfx_opacity_pop();
}

/* ---- the screen ---- */
static void board_enter_k(Board *b) {
  int adCh = b->built && b->adSig != sb_addons_sig(); if (adCh && b->kind == 1) b->nfeat = 0; /* (made with other addons on: another profile's, or one switched since: its rows asked again, nothing kept) */
  int fresh = !b->built || adCh || (b->kind == 0 && b->libVer != lib_version()), keep = b->n > 0 && !adCh;
  if (fresh) { keepItems = b->built && keep && !adCh; b->built = 1; b->libVer = lib_version(); b->adSig = sb_addons_sig(); load_catalog_rows(b, b->kind == 1, keep); keepItems = 0; int rc = 0; for (int i = 0; i < b->n; i++) rc += b->rows[i].hasDef; fprintf(stderr, "[board] %s made: %d catalog rows (addons %08x%s)\n", b->kind ? "Discover" : "Home", rc, b->adSig, adCh ? ", changed" : ""); } /* (built before: only the library moved) */
  if (b->kind == 1) { feat_fill(b); feat_arm(b); fy_enter(b); /* (the rows are where they stay: nothing lowered or dimmed on arrival) */ } /* arriving on the spotlight: the rows start where they will rest (no slide down after) */
  if (app_splash_done) timer_start(&b->fade, 0.5f); /* every switch to this tab: the rows rise in one after another (row_in) */
  for (int i = 0; i < b->n; i++) { slide_row(&b->rows[i]); tween_set(&b->rows[i].off, b->rows[i].off.to); }
  tween_set(&b->hostY, 0); b->fastBg = 1; hero_soon(b, 70);
  if (b->kind == 0) LS.snap = 1; /* (the layouts' pages where they stand, never gliding from where they were) */
}
static void board_leave(void) {
  for (int i = 0; i < 2; i++) { Board *b = &boards[i]; if (cur() == b) continue; /* another board: the last title leaves at once (its own will fade in) */
    tween_set(&b->heroA, 0); b->heroShown = 0; b->heroPhase = HP_IDLE; b->heroSet = 0; b->fadeHold = 0; }
}
static void enter_home(const void *p) { (void)p; board_leave(); board_enter_k(&boards[0]); }
static void st_leave_quiet(void);
static void leave_home(void) { st_leave_quiet(); } /* (Home left with the studio open, by the pointer: it closes, its previews gone) */
static void enter_disc(const void *p) { (void)p; board_leave(); board_enter_k(&boards[1]); }
/* the next page when the focus is a few cards from the row's end (the official apps load a catalog's pages the same
   way, with skip); a page that brings nothing new, a 404 or hasMore false ends it; a failed one is asked again later */
static void on_page(ItemList *l, int more, void *ud) {
  uintptr_t t = (uintptr_t)ud; Board *b = &boards[(t >> 31) & 1]; int row = t & 127; unsigned gen = (t >> 7) & 0xffffff;
  if ((b->gen & 0xffffff) != gen || row >= b->n) { itemlist_free(l); return; }
  Row *r = &b->rows[row]; if (!r->paging) { itemlist_free(l); return; } r->paging = 0; /* the row was filled again meanwhile */
  if (!l) { r->pageAt = app_now() + 10; return; }
  int got = l->n; if (b->kind == 1) year_keep(l); taste_hide_list(l);
  int add = 0; Item *grow = realloc(r->items.items, (size_t)(r->items.n + l->n + 1) * sizeof(Item));
  if (grow) { r->items.items = grow;
    for (int i = 0; i < l->n; i++) { int dup = 0; for (int k = 0; k < r->items.n && !dup; k++) dup = !strcmp(r->items.items[k].id, l->items[i].id); if (!dup && l->items[i].id[0]) r->items.items[r->items.n++] = l->items[i], add++; } }
  if (!add && got && r->skipAlt > r->skipAt) { r->skipAt = r->skipAlt; r->skipAlt = 0; itemlist_free(l); r->paging = 1; sb_catalog_page(&r->def, r->skipAt, on_page, tok(b, row)); return; } /* (the same titles again: this addon pages by its own size; the next ask goes from its page's end) */
  r->skipAlt = 0; r->skipAt += l->total > got ? l->total : got; if (!got || (!add && !FL.decade) || more == 0 || r->items.n >= 1000) r->more = 0;
  if (getenv("SB_SLOWLOG")) fprintf(stderr, "[cat] page of %s: %d new, %d in the row%s\n", r->title, add, r->items.n, r->more ? "" : " (the end)");
  itemlist_free(l);
}
static void row_more(Board *b, int ri) {
  if (ri < 0 || ri >= b->n) return; Row *r = &b->rows[ri];
  if (!r->more || r->paging || r->items.n - r->col > 8 || app_now() < r->pageAt) return;
  r->paging = 1; sb_catalog_page(&r->def, r->skipAt, on_page, tok(b, ri));
}
static void move_h(Board *b, int dir) {
  Row *r = &b->rows[b->rowIdx]; int old = r->col;
  r->col = dir > 0 ? (r->col + 1 < r->items.n ? r->col + 1 : r->col) : (r->col > 0 ? r->col - 1 : 0);
  if (r->col == old) { nudge_start(&r->nudge, dir > 0 ? K_RIGHT : K_LEFT); return; } /* the row's end */
  slide_row(r); hero_soon(b, hs_ms(b)); row_more(b, b->rowIdx);
}
/* Unfold, a row up or down: the card that opens is the one nearest where the unit stood, across the screen (in view as the
   row is: nothing scrolls, the focus goes straight up or down) */
static int uf_carry_col(Board *b, int from, int to) { Row *f = &b->rows[from], *t = &b->rows[to]; if (!t->items.n) return t->col;
  float x = f->col * step_of(f) - f->off.to, wt = step_of(t); int k0 = (int)(t->off.to / wt + 0.5f), sm = uf_slots(t), lo = k0 > 0 && sm > 0, s = (int)floorf(x / wt + 0.5f);
  if (s > sm) s = sm; if (s < lo) s = lo; int c = k0 + s; return c > t->items.n - 1 ? t->items.n - 1 : c < 0 ? 0 : c; }
static void uf_carry(Board *b, int from, int to) { if (b->kind != 0 || style_shown() != LY_UNFOLD || from == to || from < 0 || to < 0 || from >= b->n || to >= b->n) return;
  Row *t = &b->rows[to]; if (!t->items.n || t->col >= t->items.n) return; t->col = uf_carry_col(b, from, to); slide_row(t); }
static void spot_leave(Board *b) { b->featOn = 0; b->featAt = 0; if (b->scoped[0]) { b->scoped[0] = 0; accent_scope(NULL, NULL, NULL); } }
static int board_key(Board *b, int k) {
  if (b->ptrHold) { b->ptrHold = 0; Row *hr = b->rowIdx >= 0 && b->rowIdx < b->n ? &b->rows[b->rowIdx] : NULL; if (hr) slide_row(hr); } /* a key: the rows follow the focus again */
  if (spotOn(b)) { feat_fill(b); if (fy_key(b, k)) return 1;
    if (k == K_BACK && fy_back(b)) return 1; /* (More like this: a step back along its trail) */
    if (k == K_LEFT || k == K_RIGHT) { feat_go(b, k == K_RIGHT ? 1 : -1); sound_focus(); return 1; } /* a move by hand taps; the dots stepping by themselves do not */
    if (k == K_DOWN) { if (b->n) { int n = first_visible_row(b, 0, 1); spot_leave(b); b->rowIdx = n >= 0 ? n : 0; hero_soon(b, hs_ms(b)); } return 1; }
    if (k == K_UP) { topnav_focus(); return 1; } /* (For you: its moments first, in fy_key) */
    if (k == K_OK) { const Item *it = focused_of(b); if (it) { if (FY.on && !FY.trail) taste_row_opened(it->id); app_open_item(it); } return 1; }
    return k != K_BACK; }
  if (!b->n || b->rowIdx >= b->n) { if (k == K_UP) topnav_focus(); return 1; }
  if (b->rows[b->rowIdx].filt && filt_key(b, k)) return 1;
  if (k == K_BACK && b->kind == 1 && b->rows[b->rowIdx].filt) { topNav.idx = NAV_DISC; topnav_focus(); return 1; } /* Back on the strip: up to the bar, on Discover's own tab */
  Row *r = &b->rows[b->rowIdx];
  if (k == K_RIGHT) move_h(b, 1);
  else if (k == K_LEFT) move_h(b, -1);
  else if (k == K_DOWN) { int n = first_visible_row(b, b->rowIdx + 1, 1); if (n >= 0) { grid_carry(b, b->rowIdx, n); uf_carry(b, b->rowIdx, n); b->rowIdx = n; hero_soon(b, hs_ms(b)); disc_more(b); } else nudge_start(&r->nudge, K_DOWN); }
  else if (k == K_UP) { int n = first_visible_row(b, b->rowIdx - 1, -1); if (n >= 0) { grid_carry(b, b->rowIdx, n); uf_carry(b, b->rowIdx, n); b->rowIdx = n; hero_soon(b, hs_ms(b)); } else if (b->kind == 1) { b->featOn = 1; hero_soon(b, hs_ms(b)); feat_arm(b); } else topnav_focus(); }
  else if (k == K_OK) { const Item *it = focused_of(b); if (it) app_open_item(it); }
  else if (k == K_BACK && b->kind == 1 && r->grid) { int f = 0; while (f < b->n && !b->rows[f].filt) f++; if (f >= b->n) return 0; /* Discover's grid: Back goes to its top, the first pill (Back there: the bar) */
    b->rowIdx = f; b->rows[f].col = 0; hero_soon(b, hs_ms(b)); }
  else if (k == K_BACK && b->kind == 0) { int n = first_visible_row(b, 0, 1); if (n < 0 || n >= b->rowIdx) return 0; /* Home scrolled down: Back goes to its top row first (Back there: the bar), as Discover's grid does */
    grid_carry(b, b->rowIdx, n); uf_carry(b, b->rowIdx, n); b->rowIdx = n; hero_soon(b, hs_ms(b)); }
  else if (k == K_BACK) return 0;
  return 1;
}
static int edit_key(Board *b, int k);
static int key_home(int k) { if (ED.on) return edit_key(&boards[0], k); return board_key(&boards[0], k); } /* (the studio open: every key is its own) */
static int key_disc(int k) { return board_key(&boards[1], k); }
static const Item *focused_cur(void) { Board *b = cur(); if (b && b->kind == 1 && FY.focus) return NULL; /* (For you's moment pill: OK is its own) */ return b && !(b->kind == 0 && ED.on) ? focused_of(b) : NULL; } /* (the studio: no card menu) */
/* the pointer on a card: the highlight moves there, the row follows as for the arrows */
static void card_focus(int r, int c) { Board *b = cur(); if (!b || r >= b->n || (b->kind == 0 && ED.on)) return; Row *row = &b->rows[r]; if (c >= row->items.n) return; int was = topNav.active; if (!was && !spotOn(b) && r == b->rowIdx && c == row->col) return;
  if (!b->ptrHold) { b->ptrHold = 1; b->holdRow = spotOn(b) ? -1 : b->rowIdx; } /* pointed at: highlighted where it is, nothing slides or scrolls under the hand */
  topNav.active = 0; if (spotOn(b)) spot_leave(b); b->rowIdx = r; row->col = c; if (row->popCol != c) { row->popCol = c; focus_pop(&row->pop); } hero_soon(b, hs_ms(b)); row_more(b, r); }
static void board_tick(float dt) {
  if (SCR == SCR_HOME) homeedit_home_tick(); /* (Edit Home asked for from Settings: once Home shows) */
  { extern void edit_tick(float dt); edit_tick(dt); } home_size_tick(dt);
  disc_wait_tick(); fy_tick(&boards[1], dt);
  { static int offered; if (!offered && getenv("SB_TASTE_OFFER") && app_now() > 14 && SCR == SCR_HOME) { offered = 1; ItemList r; if (taste_row(&r, 1) > 0) tasteoffer_show(&r.items[0]); itemlist_clear(&r); } } /* (development: the end-of-film marks, for a picture) */
  for (int k = 0; k < 2; k++) { Board *bb = &boards[k]; double now = app_now(); for (int i = 0; i < bb->n; i++) { Row *r = &bb->rows[i]; if (r->retryAt > 0 && now >= r->retryAt && r->hasDef) { r->retryAt = 0; sb_catalog(&r->def, on_catalog, tok(bb, i)); } } } /* (rows that had no answer: asked again) */
  Board *b = cur(); if (!b) return; tween_tick(&FL.a, dt); if (FL.open && !filtOn(b)) filt_close(); if (b->kind == 1) filt_live(b);
  timer_tick(&b->fade, dt); nudge_tick(&b->nudge, dt);
  if (b->kind == 1) { int sp = spotOn(b), hs = b->heroSet && b->heroSpot;
    /* the rows lower and dim with the spotlight's face (it changes while the hero is invisible); its dots come with it */
    int rs = spotLike(b) && (hs || b->nfeat > 0 || b->featLoad); /* (the spotlight coming, or its list on its way: lowered already, not after its title has loaded) */ /* the rows follow the focus at once: leaving the dots, they rise and light up with the poster's own focus, not after the hero has changed */
    tween_to(&b->spotY, fy_push(), 0.42f, EASE_WEB); (void)rs; /* (lower while For you's line shows) */ /* (in the grid too: the face above shows the selected poster, the grid stays put) */
    tween_to(&b->rowsA, 1, 0.28f, EASE_CSS_EASE); tween_to(&b->spotA, hs ? 1 : 0, 0.4f, EASE_CSS_EASE); /* the rows never dimmed; the spotlight's glow with its title */
    int dOn = spotLike(b) && hs && b->nfeat && !fy_car(b); /* (For you's line: no dots, it never moves by itself) */ if (dOn != b->dotsWant) { b->dotsWant = dOn; b->dotsGo = app_now() + (dOn ? 0.1 : 0); } /* in after a 0.1 s pause */
    if (app_now() >= b->dotsGo) tween_to(&b->dotsA, dOn ? 1 : 0, dOn ? 0.35f : 0.3f, EASE_CSS_EASE); tween_tick(&b->dotsA, dt);
    tween_tick(&b->spotY, dt); tween_tick(&b->rowsA, dt); tween_tick(&b->spotA, dt);
    { int fz = sp && !topNav.active; for (int i = 0; i < b->nfeat; i++) { tween_to(&b->dotW[i], i == b->featIdx % b->nfeat ? (fz ? 60 : 34) : 10, 0.45f, EASE_SNAP); tween_tick(&b->dotW[i], dt); } } /* (focused: the current one larger, the others moving aside) */
    /* the spotlight's colours only while it has the focus */
    if (b->scoped[0] && (!sp || topNav.active)) { b->scoped[0] = 0; accent_scope(NULL, NULL, NULL); }
    else if (sp && b->nfeat && !topNav.active && !b->scoped[0] && b->heroSet && b->heroSpot) { const Item *it = &b->hero; char pu[512], lu[512]; accent_scope(it->id, sb_poster_of(it, pu, sizeof pu), sb_logo_of(it, lu, sizeof lu)); snprintf(b->scoped, sizeof b->scoped, "%s", it->id); }
    if (app_idle() < 60 && b->featAt && app_now() >= b->featAt) { b->featAt = 0;
      if (sp && !topNav.active && !fy_car(b)) { if (app_idle() < FEAT_SECS - 0.25) feat_arm(b); else feat_go(b, 1); } } } /* (something pressed meanwhile: its timer starts again) */
  if (b->heroPending && app_now() >= b->heroAt) { b->heroPending = 0; hero_apply(b); }
  hero_tick(b, dt); logos_ahead(b, 0);
  /* the rows above the focused one scroll out of the way and fade as they go (0.14 s); only the focused row and
     the next one are shown, a row coming into view fades in (0.28 s) */
  int base = b->ptrHold ? b->holdRow : b->rowIdx, fo = (focusOn(b) || (b->kind == 0 && ED.on && cur() == b)) && base >= 0, vi = fo ? base : first_visible_row(b, 0, 1); if (vi < 0) vi = 0;
  float y = 0; if (fo) for (int i = 0; i < base; i++) if (!b->rows[i].hidden && !b->rows[i].filt && !b->rows[i].shelved) y += row_h(&b->rows[i]); /* (Discover's strip stays put: the grid scrolls under it) */
  if (b->kind == 0) lay_shapes(b);
  if (b->kind == 0 && style_shown() != LY_UNFOLD) uf_frost_free(); /* (Unfold left: its frost's memory back) */
  if (b->kind == 0 && style_shown()) { lay_tick(b, dt); return; } /* (Home's other layouts: their own motion) */
  if (arrSnap && b->kind == 0) { tween_set(&b->hostY, -y); arrSnap = 0; } /* (Arrange rows moved a row: the carried one stays where it is, the page does not glide) */
  tween_to(&b->hostY, -y, 0.22f, EASE_ROW); tween_tick(&b->hostY, dt);
  int nx = first_visible_row(b, vi + 1, 1);
  for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; if (r->closing) { float k = (float)((app_now() - r->closeAt) / 0.45); if (k >= 1) { r->closing = 0; r->hidden = 1; r->hk = 1; } else r->hk = 1 - ease_apply(EASE_CSS_EASE, k); }
    else if (r->opening) { float k = (float)((app_now() - r->openAt) / 0.45); if (k >= 1) { r->opening = 0; r->hk = 1; } else r->hk = ease_apply(EASE_CSS_EASE, k); }
    tween_tick(&r->off, dt); focus_tick(&r->pop, dt); nudge_tick(&r->nudge, dt);
    int gone = i < vi && !r->filt, show = i == vi || i == nx || r->filt || (b->kind == 0 && i > vi && fits_below(b, vi, i)) || (b->kind == 1 && r->grid && i > vi && i <= vi + 3); /* (the Discover grid: the rows that fit, not only the next) */ if (r->closing) tween_to(&r->a, 0, 0.4f, EASE_CSS_EASEOUT); /* (its last title fades out with it, not in a flash) */ else if (gone) tween_to(&r->a, 0, 0.14f, EASE_CSS_EASEOUT); else tween_to(&r->a, show ? 1 : 0, 0.28f, EASE_CSS_EASE); tween_tick(&r->a, dt); }
}
/* the art a card shows: the translated poster when there is one (a card near the cursor holds its English poster
   back for up to 0.7 s while the translation is on its way) */
static const char *card_art(Row *r, const Item *it, int near, char *buf, size_t cap, int *hold, int *final) {
  *hold = 0; *final = 1; if (land(r) || !tmdb_wanted(it->id)) return NULL;
  const TmdbLoc *L = tmdb_loc(it->type, it->id, 1);
  if (L && L->poster && L->poster[0]) { snprintf(buf, cap, "%s", L->poster); char *p = strstr(buf, "/t/p/w500/"); if (p) memcpy(p, "/t/p/w342/", 10); return buf; }
  if (!L) *final = 0; /* nothing known yet (or nothing at all): asked again each frame, as before */
  if (near && !L && app_now() - r->locAt < TMDB_WAIT_CARD && tmdb_state(it->type, it->id, 1) == TMDB_PENDING) *hold = 1;
  return NULL;
}
/* the cards' resolved pictures and words start again when the items, the lookups or the language change */
static void prep_check(Row *r) {
  int ld = land(r) + 2 * (LY(r) == LY_CINEMA && !WIDE(r)); /* (a row changing layout: its cards made again; Cinema's catalogs write their own words) */
  if (r->cp && r->ncp == r->items.n && r->cpGen == tmdb_generation() && r->cpLg == i18n_gen() && r->cpLand == ld) return;
  if (r->cp && r->ncp < r->items.n && r->cpGen == tmdb_generation() && r->cpLg == i18n_gen() && r->cpLand == ld) { /* a page came: the cards made so far stay */
    CardPrep *cp = realloc(r->cp, (size_t)r->items.n * sizeof *cp); unsigned char *st = cp ? realloc(r->cpSt, (size_t)r->items.n) : NULL;
    if (cp) r->cp = cp; if (st) { r->cpSt = st; memset(r->cp + r->ncp, 0, (size_t)(r->items.n - r->ncp) * sizeof *r->cp); memset(r->cpSt + r->ncp, 0, (size_t)(r->items.n - r->ncp)); r->ncp = r->items.n; return; } }
  prep_free(r); if (!r->items.n) return;
  r->cp = calloc((size_t)r->items.n, sizeof *r->cp); r->cpSt = calloc((size_t)r->items.n, 1); if (!r->cp || !r->cpSt) { prep_free(r); return; }
  r->ncp = r->items.n; r->cpGen = tmdb_generation(); r->cpLg = i18n_gen(); r->cpLand = (unsigned char)ld;
}
/* card i's prepared look (made the first time, again only when its translated poster comes); *changed: made now */
static const CardPrep *row_prep(Row *r, int i, int near, int *hold, int *changed) {
  *hold = 0; if (changed) *changed = 0; if (!r->cp || i < 0 || i >= r->ncp) return NULL;
  CardPrep *cp = &r->cp[i]; if (r->cpSt[i] == 1) return cp;
  char lb[512]; int fin; const char *art = card_art(r, &r->items.items[i], near, lb, sizeof lb, hold, &fin);
  if (!r->cpSt[i] || art) { card_prep(cp, &r->items.items[i], land(r), art); { const Item *li = &r->items.items[i]; if (r->lcat && WIDE(r) && li->shape == 1 && li->poster[0]) { snprintf(cp->art, sizeof cp->art, "%s", li->poster); snprintf(cp->pre, sizeof cp->pre, "%s", li->poster); cp->cat = 1; } } /* (#116: a landscape catalog's card is the addon's own 16:9 art, as Stremio shows it) */ if (LY(r) == LY_CINEMA && !WIDE(r)) cp->lbl[0] = cp->left[0] = 0; /* (Cinema's catalogs: their logo in the card, drawn by the layout) */ if (changed) *changed = 1; }
  r->cpSt[i] = fin ? 1 : 2; return cp;
}
/* posters asked for before they are needed (a request is a lookup once it is loading): the next cards to the right
   and a couple behind in rows near the focus, and the first screenful of rows just off screen, so moving never
   uncovers an empty card */
/* (asked once per range: a range that stays put asks again only for a card whose translated poster came since) */
static void row_prefetch(Row *r, int slot, int from, int to) {
  if (from < 0) from = 0; if (to > r->items.n - 1) to = r->items.n - 1;
  prep_check(r); int same = r->pf[slot][0] == from && r->pf[slot][1] == to; if (same && !r->pfWait[slot]) return;
  r->pf[slot][0] = from; r->pf[slot][1] = to; int wait = 0;
  int cw = (int)own_w(r), ch = (int)own_h(r), fit = land(r) ? 1 : 0; /* (the card's own size: Home's size scales it whole) */
  img_prefetch_mode(1); /* (a look-ahead: after what is on screen) */
  for (int i = from; i <= to; i++) { int hold, ch2; const CardPrep *cp = row_prep(r, i, 0, &hold, &ch2); if (!cp) continue; if (r->cpSt[i] != 1) wait = 1;
    const Item *it = &r->items.items[i]; if (r->cpSt[i] != 1 && !land(r) && tmdb_wanted(it->id) && tmdb_state(it->type, it->id, 1) == TMDB_PENDING) continue; /* its translated poster still being looked up: not the English one now (it would be fetched and decoded twice); asked once the answer is in */
    if ((!same || ch2) && cp->pre[0]) img_get_shaped(cp->pre, cw, ch, CARD_R, fit); }
  img_prefetch_mode(0);
  r->pfWait[slot] = (unsigned char)wait;
}
/* "its trailer is playing": three slim bars rising and falling out of step, on a small glass chip in the card's
   top left corner, both in the person's theme colour (it comes and goes with the trailer) */
static Row *mkRow; static int mkCol = -1;
#define playing_mark board_playing_mark /* (the Library draws it too) */
static uint32_t ltNow = 0xff3a3550u; /* (the colour Home shows now: lay_theme moves it) */
void board_playing_mark(float x, float y, float h, float a) {
  float cw = 58, chh = 40, px = x + 14, py = y + 14; (void)h; double t = app_now(); /* the top left corner: clear of the title and progress at the bottom */
  gfx_opacity_push(a); { float tt = (float)t; lglass_light(0.018f * sinf(tt * 0.157f) + 0.012f * sinf(tt * 0.263f + 1.3f) + 0.008f * sinf(tt * 0.411f + 4.1f)); } /* the same glass as the bar and the player, its light wandering */
  uint32_t ac = (app_is_board(SCR) ? ltNow : ACC) | 0xff000000u, ad = col_mix(ac, 0xff000000u, 0.55f); /* (the colour Home shows now: a dynamic accent's title colour, else the chosen one; elsewhere the app's) */
  lglass_shell(px, py, cw, chh, chh / 2, col_mix(RGBA(12, 11, 17, 150), ad, 0.55f), 1); lglass_light(0); /* (the glass in the theme's own colour) */
  gfx_rrect(px, py, cw, chh, chh / 2, col_alpha(ac, 0.22f)); gfx_ring(px, py, cw, chh, chh / 2, 1.5f, col_alpha(ac, 0.55f));
  for (int i = 0; i < 3; i++) { float k = 0.5f + 0.5f * sinf((float)(t * 5.2 + i * 1.9)), bh = 8 + 14 * k, bx = px + 17 + i * 9;
    gfx_rrect(bx, py + chh / 2 + 11 - bh, 5, bh, 2.5f, i == 1 ? WHITE_A(250) : col_mix(ac, 0xffffffffu, 0.45f)); } /* (the bars: the accent made light, the middle one white) */
  gfx_opacity_pop();
}
/* the strip, as the official Discover's: a type, one of its catalogs, the catalog's genre (when it has genres); each a
   pill with its value; OK on one opens its list under it */
static int curOpt; static char optType[16][16]; /* the list's choice in use; the types behind the type list */
static int disc_genres(char (*out)[48], int max, int *req) { return disc_cat_genres(out, max, req); }
static const char *type_txt(const char *t) { return !strcmp(t, "*") ? T("All") : !strcmp(t, "movie") ? T("Films") : !strcmp(t, "series") ? T("Series") : t; }
static const char *chip_txt(int i, char *buf, size_t cap) {
  if (FL.open && FL.which == i && FL.idx >= 0 && FL.idx < FL.n) { /* open: the choice the highlight is on (a catalog without its addon) */
    if (i == 1) { static CatalogDef cs[64]; int nc = disc_cats(cs, NULL, 64); if (FL.idx < nc) { snprintf(buf, cap, "%s", cs[FL.idx].title); return buf; } }
    return FL.opt[FL.idx]; }
  if (i == 0) return type_txt(FL.type[0] ? FL.type : "movie");
  if (i == 1) { static CatalogDef cs[64]; int nc = disc_cats(cs, NULL, 64); if (!nc) return T("Catalog"); snprintf(buf, cap, "%s", cs[FL.cat < nc ? FL.cat : 0].title); return buf; }
  return FL.genre[0] ? FL.genre : T("All genres");
}
static int filt_chips(void) { char g[2][48]; int req; return disc_genres(g, 2, &req) > 0 ? 3 : 2; }
static void filt_chip_focus(int r, int c) { Board *b = cur(); if (!b || r >= b->n) return; if (FL.open) { if (c == FL.which) FL.idx = -1; return; } /* (open: the pointer on its pill puts the highlight back on it) */ topNav.active = 0; if (spotOn(b)) { b->featOn = 0; b->featAt = 0; } b->rowIdx = r; b->rows[r].col = c; hero_soon(b, hs_ms(b)); }
#define FL_PAD 12.0f        /* an open list: its gap from its pill */
#define OPT_TW 520.0f       /* a choice's words at most this wide (an ellipsis after) */
#define OPT_H 46.0f         /* a choice: a little smaller than its pill (56), centred on the same line */
#define OPT_PX 22
#define OPT_PAD 18.0f
/* a pill's chevron, centred at (cx, cy): pointing to where its choices open when closed, back to the pill when they are
   open, turning over as they open and close; two short strokes of dots, nothing else */
static void chev_draw(float cx, float cy, float k, int rtl, uint32_t col) {
  float an = rtl ? 1.5708f + 3.1416f * k : -1.5708f - 3.1416f * k, c = cosf(an), sn = sinf(an); /* (right closed, left open; mirrored) */ const float P[3][2] = { { -6.5f, -3.2f }, { 0, 3.2f }, { 6.5f, -3.2f } };
  for (int sgm = 0; sgm < 2; sgm++) for (int q = 0; q <= 10; q++) { float t = q / 10.0f, x = P[sgm][0] + (P[sgm + 1][0] - P[sgm][0]) * t, y = P[sgm][1] + (P[sgm + 1][1] - P[sgm][1]) * t;
    gfx_circle(cx + x * c - y * sn, cy + x * sn + y * c, 1.45f, col); }
}
static float filt_list_w(void) { float w = FL.listW, m = FL.roomMax > 200 ? FL.roomMax : 900; return w < m ? w : m; } /* the room its line takes: all of it, or what the row has left (then it scrolls) */
/* the strip's one highlight, on a pill (code < 100) or an open pill's choice (100 + its index): where it is now */
static void hl_rect(int c, float *x, float *w) {
  if (c < 100) { int i = c < FL.nchip ? c : 0; *x = FL.cx[i]; *w = FL.cw[i]; return; }
  int j = c - 100; if (j < 0 || j >= FL.n) { *x = FL.cx[FL.which < FL.nchip ? FL.which : 0]; *w = 0; return; }
  float k = ease_apply(EASE_CSS_EASEOUT, FL.a.v), ox = FL.ox[j] - FL.sxd - 24 * (1 - k); *w = FL.ow[j]; *x = app_rtl() ? FL.rx0 + FL.rroom - ox - *w : FL.rx0 + ox;
}
static float hl_over(float hx, float hw, float x, float w) { float l = hx > x ? hx : x, r = hx + hw < x + w ? hx + hw : x + w; return w > 0 && r > l ? (r - l) / w : 0; } /* how much of a box the highlight covers */
static void filt_draw(Board *b, Row *r, int ri, float y, float rowA, int active) {
  int rtl = app_rtl(), n = filt_chips(); if (r->col >= n) r->col = n - 1; float h = 56, cy = y + 24; char buf[3][96]; const char *t[3]; float tw[3], w[3], tot = 0;
  gfx_opacity_push(rowA); FL.y = cy; FL.nchip = n;
  for (int i = 0; i < n; i++) { t[i] = chip_txt(i, buf[i], sizeof buf[i]); tw[i] = text_width(t[i], 24, 700, 0); float ww = 26 + tw[i] + 10 + 18 + 26;
    if (FL.wt[i].v < 1) tween_set(&FL.wt[i], ww); else if (fabsf(FL.wt[i].to - ww) > 0.5f) tween_to(&FL.wt[i], ww, 0.24f, EASE_ROW); tween_tick(&FL.wt[i], app_dt()); w[i] = FL.wt[i].v; /* (its words changed: it widens or narrows smoothly) */
    tot += w[i] + (i ? 12 : 0); }
  FL.roomMax = SB_W - 96 - tot - FL_PAD; /* (what the row has left for an open pill's choices) */
  float ka = FL.which < n && FL.a.v > 0.001f ? ease_apply(EASE_CSS_EASEOUT, FL.a.v) : 0, full = ka > 0 ? filt_list_w() : 0, room = (FL_PAD + full) * ka; tot += room; /* an open pill's room, on its right: the pills after it move aside */
  float x = SB_W / 2 - tot / 2; /* centred under the spotlight */
  for (int i = 0; i < n; i++) { float px = rtl ? SB_W - x - w[i] : x; FL.cx[i] = px; FL.cw[i] = w[i]; x += w[i] + 12; if (i == FL.which) x += room; }
  /* the open pill's room and where its line is scrolled to (the focused choice in view) */
  if (FL.which < n) { float px = FL.cx[FL.which], pw = FL.cw[FL.which]; FL.rroom = full * ka; FL.rfull = full; FL.rx0 = rtl ? px - FL_PAD - FL.rroom : px + pw + FL_PAD;
    float want = strip_drawn(FL.sx.to, FL.listW, full); if (FL.open && FL.idx >= 0 && FL.idx < FL.n) want = strip_target(want, FL.ox[FL.idx], FL.ow[FL.idx], FL.listW, full); /* (the focused one whole, clear of the faded ends) */
    if (fabsf(want - FL.sx.to) > 0.5f) tween_to(&FL.sx, want, 0.24f, EASE_ROW); tween_tick(&FL.sx, app_dt()); FL.sxd = strip_drawn(FL.sx.v, FL.listW, full); } /* (drawn never past an end, whatever the glide is doing) */
  /* the highlight: one accent pill gliding from where the focus was to where it is (both as they stand this frame) */
  int fi = !active ? -1 : FL.open ? (FL.idx >= 0 ? 100 + FL.idx : FL.which) : r->col;
  if (fi >= 0 && fi != FL.hTo) { if (FL.ha.v < 0.01f) FL.hFrom = fi; else FL.hFrom = FL.hTo; FL.hTo = fi; tween_set(&FL.hk, 0); tween_to(&FL.hk, 1, GLIDE_DUR, GLIDE_EASE); }
  tween_to(&FL.ha, fi >= 0 ? 1 : 0, 0.16f, EASE_IN_OUT); tween_tick(&FL.hk, app_dt()); tween_tick(&FL.ha, app_dt());
  float hx = 0, hw = 0, hh = h, ha = FL.ha.v; { float ax, aw, bx2, bw2; hl_rect(FL.hFrom, &ax, &aw); hl_rect(FL.hTo, &bx2, &bw2); float g = FL.hk.v; if (aw <= 0) { ax = bx2; aw = bw2; } hx = ax + (bx2 - ax) * g; hw = aw + (bw2 - aw) * g;
    float ah = FL.hFrom >= 100 ? OPT_H : h, bh = FL.hTo >= 100 ? OPT_H : h; hh = ah + (bh - ah) * g; } /* (its height too: a choice is smaller than a pill) */
  /* the pills (quiet), the highlight over them, then their words (taking the highlight's colours where it lies) */
  for (int i = 0; i < n; i++) { int set = i == 2 && FL.genre[0]; float px = FL.cx[i]; gfx_rrect(px, cy, w[i], h, h / 2, WHITE_A(active ? 24 : 18)); gfx_ring(px, cy, w[i], h, h / 2, set ? 2 : 1, set ? col_alpha(ACC2, 0.9f) : WHITE_A(36)); }
  if (ha > 0.001f && hw > 1) { float nx = nudge_x(&r->nudge); int inLine = FL.hFrom >= 100 && FL.hTo >= 100 && FL.rroom > 1; if (inLine) gfx_clip_push(FL.rx0, cy - 8, FL.rroom, h + 16); lglass_accent(hx + nx, cy + (h - hh) / 2, hw, hh, hh / 2, ha); if (inLine) gfx_clip_pop(); } /* (along the choices: inside their room) */
  for (int i = 0; i < n; i++) { int set = i == 2 && FL.genre[0]; float px = FL.cx[i], u = hl_over(hx, hw, px, w[i]) * ha;
    uint32_t tc = col_mix(WHITE_A(set ? 255 : 225), ACC_FG, u); float tx = rtl ? px + w[i] - 26 - tw[i] : px + 26;
    gfx_clip_push(px + 12, cy, w[i] - 24 - 18, h); text_draw(t[i], tx, cy + h / 2 - text_line_height(24) / 2, 24, 700, tc, 0, 0, ALIGN_LEFT); gfx_clip_pop(); /* (inside its pill while it changes size) */
    float ax = rtl ? px + 26 - 2 : px + w[i] - 26 - 18 + 2, ay = cy + h / 2 - 9, rk = i == FL.which ? FL.a.v : 0;
    chev_draw(ax + 9, ay + 9, ease_apply(EASE_CSS_EASEOUT, rk), rtl, tc); /* its chevron turns over as its choices open and close */
    hit_add(px, cy, w[i], h, filt_chip_focus, NULL, ri, i); }
  FL.hx = hx; FL.hw = hw;
  gfx_opacity_pop();
}
/* the list under a pill: its choices, the one in use ticked; Up / Down, OK chooses, Back closes */
static void filt_open(int which) {
  FL.which = which; FL.n = 0; FL.idx = 0; FL.top = 0; curOpt = 0;
  if (which == 0) { static char tt[15][16]; int nt = sb_disc_types(tt, 15), k = 0; if (nt >= 2) snprintf(optType[k++], 16, "*"); /* (two types or more: All first) */
    for (int i = 0; i < nt; i++) snprintf(optType[k++], 16, "%s", tt[i]);
    for (int i = 0; i < k && i < 200; i++) { snprintf(FL.opt[i], sizeof FL.opt[i], "%s", type_txt(optType[i])); if (!strcmp(optType[i], FL.type)) curOpt = i; } FL.n = k; }
  else if (which == 1) { static CatalogDef cs[64]; static char an[64][64]; int nc = disc_cats(cs, an, 64);
    for (int i = 0; i < nc && i < 200; i++) snprintf(FL.opt[i], sizeof FL.opt[i], "%s%s%s", cs[i].title, an[i][0] ? " · " : "", an[i]); FL.n = nc; curOpt = FL.cat < nc ? FL.cat : 0; }
  else { int req, k = 0; static char g[199][48]; int ng = disc_genres(g, 199, &req); if (!req) snprintf(FL.opt[k++], sizeof FL.opt[k], "%s", T("All genres"));
    for (int i = 0; i < ng && k < 200; i++) { snprintf(FL.opt[k], sizeof FL.opt[k], "%s", g[i]); if (!strcmp(g[i], FL.genre)) curOpt = k; k++; } FL.n = k; }
  FL.idx = curOpt; if (FL.idx > 3) FL.top = FL.idx - 3; FL.listW = 0; for (int i = 0; i < FL.n; i++) { { float tw = text_width(FL.opt[i], OPT_PX, 700, 0); FL.ow[i] = (tw < OPT_TW ? tw : OPT_TW) + 2 * OPT_PAD; } /* (as drawn: bold, a long name cut at OPT_TW) */ FL.ox[i] = FL.listW; FL.listW += FL.ow[i] + (i + 1 < FL.n ? 6 : 0); } tween_set(&FL.sx, 0); /* (the choices in one line, measured once) */
  FL.open = 1; tween_set(&FL.a, 0); tween_to(&FL.a, 1, 0.32f, EASE_CSS_EASEOUT); sound_focus(); /* its choices open out in the line, the pills after it move aside */
}
static void filt_close(void) { if (!FL.open) return; FL.open = 0; tween_to(&FL.a, 0, 0.26f, EASE_IN_OUT); } /* its choices go back into the pill, the pills after it close the gap */
static void filt_apply(Board *b) { /* the listing asked again with the strip's choice; the focus stays on the strip, on the same pill */
  int col = FL.which < 3 ? FL.which : 0; load_catalog_rows(b, 1, 0); b->rowIdx = 0; if (b->n && b->rows[0].filt) b->rows[0].col = col; b->featOn = 0; timer_start(&b->fade, 0.5f); for (int i = 0; i < b->n; i++) { slide_row(&b->rows[i]); tween_set(&b->rows[i].off, b->rows[i].off.to); }
}
static void genre_default(void) { int req; char g[1][48]; FL.genre[0] = 0; if (disc_genres(g, 1, &req) > 0 && req) snprintf(FL.genre, sizeof FL.genre, "%s", g[0]); } /* (a genre the catalog needs: its first, as the official app) */
static int filt_set(int i) { /* the choice i of the open pill taken (the official rules: a type resets its catalog and genre, a catalog its genre); 1 when it changed */
  if (i < 0 || i >= FL.n) return 0; int ch = 0;
  if (FL.which == 0) { if (i < 16 && strcmp(optType[i], FL.type)) { snprintf(FL.type, sizeof FL.type, "%s", optType[i]); FL.cat = 0; genre_default(); ch = 1; } }
  else if (FL.which == 1) { if (i != FL.cat) { FL.cat = i; genre_default(); ch = 1; } }
  else { int req; char g[1][48]; disc_genres(g, 1, &req); const char *v = !req && i == 0 ? "" : FL.opt[i]; if (strcmp(v, FL.genre)) { snprintf(FL.genre, sizeof FL.genre, "%s", v); ch = 1; } }
  if (ch) curOpt = i; return ch;
}
static void filt_choose(Board *b) {
  int i = FL.idx; if (i < 0 || i >= FL.n) { filt_close(); return; }
  int ch = filt_set(i); filt_close(); sound_play(SND_TOGGLE); if (ch) filt_apply(b);
}
/* the highlight resting on a choice: it applies by itself, the line staying open (as the Library's filters do) */
static void filt_live(Board *b) { if (!FL.open || FL.idx < 0 || FL.idx == curOpt || app_now() - FL.restAt < 0.7) return; if (filt_set(FL.idx)) filt_apply(b); }
#define FL_LH 54.0f
#define FL_VIS 7
static void filt_pick(int i, int bb) { (void)bb; Board *b = cur(); if (!b || !FL.open) return; if (FL.idx != i) { FL.idx = i; FL.restAt = app_now(); return; } filt_choose(b); }
/* (the pointer on the open pill itself: the highlight goes back onto it) */
static void filt_list_draw(Board *b) {
  float a = FL.a.v; if (b->kind != 1 || a <= 0.001f || FL.which >= FL.nchip) return; int rtl = app_rtl(), live = FL.open && a > 0.5f;
  /* an open pill's choices: in the same line, on its right (the pills after it have moved aside for them); the room
     opens out from the pill and the choices slide in from it; more than fit: the line scrolls to the focused one and
     its words fade into the end that has more beyond it (ui/strip.h). The strip's highlight comes along them (drawn
     with the strip) */
  float room = FL.rroom, ph = 56, x0 = FL.rx0, y0 = FL.y;
  if (room < 2) return;
  int mb = strip_more_before(FL.sxd), ma = strip_more_after(FL.sxd, room, FL.listW), fl = rtl ? ma : mb, fr = rtl ? mb : ma; /* (the start is on the right in RTL) */
  gfx_clip_push(x0, y0 - 8, room, ph + 16); gfx_opacity_push(a * a);
  for (int i = 0; i < FL.n; i++) { float cx, w; hl_rect(100 + i, &cx, &w); if (cx + w < x0 - 2 || cx > x0 + room + 2) continue;
    int cur = i == curOpt; float u = hl_over(FL.hx, FL.hw, cx, w) * FL.ha.v;
    float oy = y0 + (ph - OPT_H) / 2; /* (centred on the pills' line) */
    if (cur && u < 0.5f) { float k = strip_fade_at(cx + w / 2, x0, room, fl, fr); if (k > 0.05f) gfx_ring(cx, oy, w, OPT_H, OPT_H / 2, 1.5f, WHITE_A((int)(70 * k))); } /* the one in use */
    text_draw_hfade(FL.opt[i], cx + OPT_PAD, oy + OPT_H / 2 - text_line_height(OPT_PX) / 2, OPT_PX, cur ? 700 : 600, col_mix(WHITE_A(cur ? 255 : 200), ACC_FG, u), 0, OPT_TW, x0, room, fl, fr);
    if (live) hit_add(cx, oy, w, OPT_H, filt_pick, NULL, i, 0); }
  gfx_opacity_pop(); gfx_clip_pop();
}
static int filt_key(Board *b, int k) { /* the strip's own keys; 0: as any row */
  Row *r = &b->rows[b->rowIdx];
  if (FL.open) {
    if (k == K_RIGHT || k == K_LEFT) { int d = app_mirror_key(k) == K_RIGHT ? 1 : -1, n = filt_chips(); /* along the open line; before its first choice, the pill itself; past either end, the next pill */
      FL.restAt = app_now();
      if (FL.idx + d >= 0 && FL.idx + d < FL.n) FL.idx += d;
      else if (d < 0 && FL.idx == 0) FL.idx = -1;
      else if (d < 0 && FL.idx < 0) { filt_close(); if (r->col > 0) r->col--; else nudge_start(&r->nudge, k); }
      else if (d > 0 && FL.idx < 0 && FL.n) FL.idx = 0;
      else { filt_close(); if (r->col + 1 < n) r->col++; else nudge_start(&r->nudge, k); }
      sound_focus(); }
    else if (k == K_OK) { if (FL.idx < 0) filt_close(); else filt_choose(b); } /* OK on the pill: closed again */
    else if (k == K_BACK || k == K_UP || k == K_DOWN) { filt_close(); }
    return 1; }
  int n = filt_chips();
  if (k == K_RIGHT || k == K_LEFT) { int d = app_mirror_key(k) == K_RIGHT ? 1 : -1; if (r->col + d < 0 || r->col + d >= n) nudge_start(&r->nudge, k); else { r->col += d; sound_focus(); } return 1; }
  if (k == K_OK) { filt_open(r->col); return 1; }
  return 0;
}
/* a card's place while its row reorders: from where it stood (at the row's scroll then) to where it is now, eased; a
   new one fades in (*fa) */
static float move_x(Row *r, int i, float x, float step, float *fa) {
  if (fa) *fa = 1; if (r->moveAt <= 0) return x; float t = (float)((app_now() - r->moveAt) / 0.5); if (t >= 1) { r->moveAt = 0; return x; }
  float k = t < 0.5f ? 4 * t * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) * (-2 * t + 2) / 2; int o = i < 48 ? r->oldIdx[i] : -1;
  if (o < 0) { if (fa) *fa = k; return x; } float ox = row_x0(r) + o * step - r->moveOff; if (app_rtl()) ox = SB_W - ox - card_w(r); return ox + (x - ox) * k; }
/* Cinema's card words: the title's logo low in the card's corner over a veil from its foot (its name, bold, without
   one); a Top 10 its figure in the top corner */
static void cine_words(const Row *r, int i, const Item *it, float x, float y, float w, float h) {
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float pad = 16, sx = rtl ? x + w - pad : x + pad;
  gfx_rrect_v(x, y + h * 0.45f, w, h * 0.55f, CARD_R, BLACK_A(0), BLACK_A(200));
  char lu[512]; logo_src(it, lu, sizeof lu); float lw, lh; GLuint lt;
  if (lu[0] && !img_failed(lu) && logo_fit(lu, w * 0.55f, h * 0.3f, &lw, &lh, &lt)) gfx_image(lt, rtl ? sx - lw : sx, y + h - pad - lh, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1);
  else text_draw(it->name, sx, y + h - pad - text_line_height(26), 26, 800, WHITE_A(255), -0.5f, w - 2 * pad, al);
  if (r->shape == SH_TOP && i >= 0 && i < 10) { char nb[4]; snprintf(nb, sizeof nb, "%d", i + 1); 
    text_draw(nb, rtl ? x + w - 12 : x + 16, y + 6, 64, 800, BLACK_A(110), -1.0f, 0, al); text_draw(nb, rtl ? x + w - 14 : x + 14, y + 4, 64, 800, WHITE_A(245), -1.0f, 0, al); } } /* (a soft shadow under it: any picture) */
/* a word of the name starting with one of these (never inside one: "Christopher" is no top) */
static int rank_name(const char *t) { static const char *const W[] = { "top", "trending", "popular", "most watched" };
  for (const char *p = t; *p; p++) { if (p != t && ((unsigned char)p[-1] >= 128 || isalnum((unsigned char)p[-1]))) continue; for (int i = 0; i < 4; i++) if (!strncasecmp(p, W[i], strlen(W[i]))) return 1; } return 0; }
/* Cinema: the first catalog named for a ranking (5 titles or more) a Top 10, one per Home. A catalog still on its way keeps
   its place in this (no shape moves when it comes); one that came empty has none */
static void lay_shapes(Board *b) {
  int ly = b->kind == 0 ? style_shown() : 0, top = 0;
  for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; unsigned char sh = SH_NONE;
    int cat = r->hasDef && !r->shelved && !r->closing, there = cat ? !(r->answered && !r->items.n) : 0;
    if (ly == LY_CINEMA && there && !top && rank_name(r->title) && (!r->answered || r->items.n >= 5)) { sh = SH_TOP; top = 1; }
    if (sh != r->shape) { r->shape = sh; slide_row(r); tween_set(&r->off, r->off.to); } } }
/* a channel as a tile (Unfold's open row): dark glass, its logo in the middle, its name under it */
static void live_tile(const Item *it, float x, float y, float w, float h, int bold) {
  int bare = bold == 2, nobox = bold >= 2; if (bold == 3) bold = 0; /* (2: in Unfold's unit, no box of its own nor its name, which the unit's words carry; the logo alone. 3: Unfold's row, its box drawn by the row at the card's own size and corner) */
  if (!strcmp(it->id, LIVE_ALL_ID)) { if (!nobox) livewall_card(x, y, w, h, CARD_R, 0); return; }
  if (!nobox) { gfx_rrect(x, y, w, h, CARD_R, RGB(0x1c, 0x1f, 0x28)); gfx_rrect_v(x, y, w, h * 0.6f, CARD_R, WHITE_A(10), WHITE_A(0)); }
  const char *art = it->logo[0] ? it->logo : it->poster[0] ? it->poster : it->background; float npx = h > 200 ? 24 : 20; int nl = 1; if (!bare) { while (npx > 18 && text_wrap_count(it->name, w - 24, 3, (int)npx, bold ? 700 : 600, 0) > 2) npx -= 2; nl = text_wrap_count(it->name, w - 24, 2, (int)npx, bold ? 700 : 600, 0); if (nl < 1) nl = 1; } /* (its name whole: on two lines when one is not enough, smaller for a long one; the logo's box gives it the room) */
  float nlh = text_line_height((int)npx), nh = nlh * nl, lb = bare ? h - 24 : h - nh - 18 - 12, lbw = w * (bare ? 0.5f : 0.66f), lbh = lb * (bare ? 0.5f : 0.62f);
  float asp; GLuint t = art[0] ? (bare ? img_get(art, (int)(UF_AW * 0.5f), (int)((UF_SH - 24) * 0.5f), &asp) : img_get(art, (int)lbw, (int)lbh, &asp)) : 0; /* (in the unit: the logo asked for at the open art's size whatever the unit's width now, one picture while it opens) */
  if (t && asp > 0) { float lw = lbw, lh = lw / asp; if (lh > lbh) { lh = lbh; lw = lh * asp; } gfx_image(t, x + w / 2 - lw / 2, y + 12 + lb / 2 - lh / 2, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1); }
  else { char in[8] = ""; int n = 0, w0 = 1; for (const char *p = it->name; *p && n < 3; p++) { unsigned char ch = (unsigned char)*p; if (ch == ' ' || ch == '-' || ch == '_' || ch == '.') { w0 = 1; continue; } if (w0 && ch < 128 && isalnum(ch)) in[n++] = (char)toupper(ch); w0 = 0; } /* (no logo: its initials, as the badges have) */
    if (!n) snprintf(in, sizeof in, "TV"); int ipx = (int)(lbh * 0.7f);
    if (bare) { int bp = (int)((UF_SH - 24) * 0.5f * 0.7f); float k = lbh * 0.7f / bp, cx = x + w / 2, cy0 = y + 12 + lb / 2; gfx_scale_push(k, k, cx, cy0); text_draw(in, cx, cy0 - text_line_height(bp) / 2.0f, bp, 800, WHITE_A(200), 1.0f, 0, ALIGN_CENTER); gfx_scale_pop(); } /* (in the unit: one size made, scaled with the band) */
    else text_draw(in, x + w / 2, y + 12 + lb / 2 - text_line_height(ipx) / 2.0f, ipx, 800, WHITE_A(200), 1.0f, w * 0.8f, ALIGN_CENTER); }
  if (!bare) { if (nl > 1) text_draw_wrapped(it->name, x + w / 2, y + h - 18 - nh, w - 24, 2, (int)npx, bold ? 700 : 600, bold ? WHITE_A(255) : WHITE_A(200), 0, ALIGN_CENTER, nlh); else text_draw(it->name, x + w / 2, y + h - 18 - nh, (int)npx, bold ? 700 : 600, bold ? WHITE_A(255) : WHITE_A(200), 0, w - 24, ALIGN_CENTER); }
  if (live_pinned(it->id)) { int far = (app_rtl() != 0) == (bare != 0); icon_draw("star", far ? x + w - (bare ? 18 : 12) - (bare ? 28 : 22) : x + (bare ? 18 : 12), y + (bare ? 18 : 12), bare ? 28 : 22, RGB(0xf5, 0xc5, 0x18)); } } /* (a favourite: its star; in the unit on the leading corner, the far one melts into the words) */
static int badge(const Row *r) { return r->round; } /* a live row's round badges */
static float ufNameK = 1; /* (Unfold: how much of a badge's name shows; a row opening lets the names go first, before its badges grow into tiles with names of their own) */
/* a card at Home's size: drawn at its own size and scaled whole, its words and badges with it (never words spilling
   out of a small card) */
static void card_at(const Row *r, const Item *it, const CardPrep *cp, float x, float y, float cw, float ch, int load, int bold, int gone) {
  int ly = LY(r); float k = ly == LY_UNFOLD ? ch / own_h(r) : RK(r); if (k != 1) { gfx_scale_push(k, k, x, y); cw /= k; ch /= k; }
  if (ly == LY_UNFOLD) { cw = roundf(cw); ch = roundf(ch); } /* (Unfold: its own size whole, 240 never 239.99: the picture asked for is the one made, never a blank card for a frame while a row grows) */
  if (r->round && !badge(r)) live_tile(it, x, y, cw, ch, bold);
  else if (r->round && ly == LY_UNFOLD) { card_draw_round(it, x, y, cw); int wt = bold ? 700 : 600, px = 20; float nw = cw + 12; uint32_t nc = bold ? WHITE_A(255) : WHITE_A(200); /* (Unfold's small badge: its name whole under it, on two lines and smaller when one is not enough, never "SKY CINE...") */
    while (px > 16 && text_wrap_count(it->name, nw, 3, px, wt, 0) > 2) px -= 2; int nl = text_wrap_count(it->name, nw, 2, px, wt, 0); nc = col_alpha(nc, ufNameK);
    if (ufNameK <= 0.003f) {} else if (nl > 1) text_draw_wrapped(it->name, x + cw / 2, y + ch + 10, nw, 2, px, wt, nc, 0, ALIGN_CENTER, px * 1.18f); else text_draw(it->name, x + cw / 2, y + ch + 10, px, wt, nc, 0, 0, ALIGN_CENTER); }
  else if (r->round) { card_draw_round(it, x, y, cw); text_draw(it->name, x + cw / 2, y + ch + 14, 22, bold ? 700 : 600, bold ? WHITE_A(255) : WHITE_A(200), 0, cw + 8, ALIGN_CENTER); }
  else { int sh = gone ? card_draw_wh(it, x, y, cw, ch, land(r), r->label, 0) : card_draw_prep(it, cp, x, y, cw, ch, land(r), r->label, load);
    if (ly == LY_CINEMA && !WIDE(r) && sh >= 0 && strcmp(it->id, LIVE_ALL_ID)) { int in = r->items.n && (uintptr_t)it >= (uintptr_t)r->items.items && (uintptr_t)it < (uintptr_t)(r->items.items + r->items.n); cine_words(r, in ? (int)(it - r->items.items) : -1, it, x, y, cw, ch); } } /* (a stand-in already says its name) */
  if (k != 1) gfx_scale_pop(); }
static int tr_can(const Row *r);
/* the trailer's card at full growth, from the poster at rest (fx: its left, already mirrored; cy: its top): 16:9, a little
   shorter than the poster (TR_HK) and scaled up a touch (TR_S) about its own middle, kept inside the screen's margins;
   dL / dR: how far the cards on its left / right move so they keep their gap to it */
#define TR_HK 0.92f
#define TR_S 1.06f
static void tr_full(const Row *r, float fx, float cy, float *L, float *T, float *W, float *H, float *dL, float *dR) {
  int lw = WIDE(r) || land(r); /* (a 16:9 card already: Continue Watching, Cinema's cards: it plays in it as it is) */
  float cw = card_w(r), ch = card_h(r), w = lw ? cw : ch * TR_HK * 16 / 9.0f, h = lw ? ch : ch * TR_HK;
  float l = app_rtl() ? fx + cw - w : fx; w *= TR_S; l -= (w - w / TR_S) / 2; h *= TR_S; /* (grown to its reading side, then scaled about its middle) */
  if (l + w > SB_W - 48) l = SB_W - 48 - w; if (l < 48) l = 48;
  *L = l; *W = w; *H = h; *T = cy + (ch - h) / 2; *dL = l - fx; *dR = (l + w) - (fx + cw); }
static void uf_row_draw(Board *b, Row *r, int ri, float y, int near, float rowA);
static void row_draw0(Board *b, Row *r, int ri, float y, int near, float rowA);
static int ed_i(const char *key);
/* a row of Home (Arrange rows draws them itself, smaller: ov_draw) */
static void row_draw(Board *b, Row *r, int ri, float y, int near, float rowA) { row_draw0(b, r, ri, y, near, rowA); }
static void ov_draw(Board *b, float kk);
static void row_draw0(Board *b, Row *r, int ri, float y, int near, float rowA) {
  if (r->filt) { filt_draw(b, r, ri, y, rowA, focusOn(b) && ri == b->rowIdx); return; }
  int ly = LY(r); if (ly == LY_UNFOLD) { uf_row_draw(b, r, ri, y, near, rowA); return; } /* (Unfold: its own, the focused card opening into its unit) */
  int rtl = app_rtl(); float lh = text_line_height(title_px(r)), melt = btr_melt();
  int active = focusOn(b) && ri == b->rowIdx;
  /* first launch: each row rises 30 px and fades in, 60 ms after the one above */
  float d = 0.04f + (ri < 3 ? ri : 3) * 0.06f, rx = app_revealing() ? 30 * (1 - ease_apply(EASE_WEB, app_reveal_x(d, 0.5f))) : 0, ra = ease_apply(EASE_CSS_EASE, app_reveal_x(d, 0.4f)) * rowA;
  /* the trailer: rows at .75; the focused row (its title, its cards and the floating copy, as one group) to .19 */
  float ta = ra * (1 - (active || b->kind == 1 ? (ly == LY_CINEMA ? 0.4f : 0.81f) : 0.25f) * melt), ca = ta; /* (Cinema: its shelf at .6 over the trailer) */ /* (Discover: every line melts as Home's focused row does; the selected poster stays clear, below) */
  if (ta <= 0.001f && ca <= 0.001f) return;
  if (!r->locAt && r->items.n && near) r->locAt = app_now();
  gfx_offset_push(nudge_x(&r->nudge), nudge_y(&r->nudge) + rx);
  if (ta < 1) gfx_opacity_push(ta);
  if (ovNoTitle) ;
  else if (ly) text_draw(T(r->title), rtl ? SB_W - 48 : 48, y + BL(tpx_f(r)) - BL(title_px(r)), title_px(r), 700, WHITE_A(255), -0.3f, SB_W - 96 - (ly == LY_CINEMA ? 150 : 0), rtl ? ALIGN_RIGHT : ALIGN_LEFT); /* (its baseline where the layout sets it; Cinema: its place among the rows at the line's far end) */
  else if (!r->grid) text_draw(T(r->title), rtl ? SB_W - 52 : 52, y + 18 * GK(r), title_px(r), 700, RGB(0xe9, 0xe9, 0xee), -0.3f, SB_W - 104, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  if (ta < 1) gfx_opacity_pop();
  float cy = ly ? y + cards_dy(r) + (ly == LY_CINEMA && r->round ? (CI_H - CI_RD) / 2 * RK(r) : 0) : r->grid ? y + 18 : y + 18 * GK(r) + lh + 26 * GK(r), step = step_of(r), off = r->off.v, cw = card_w(r), ch = card_h(r); /* (Cinema's badges: in the middle of its shelf) */
  int i0 = (int)(off / step) - 1, i1 = (int)((off + SB_W - 48) / step) + 1; if (i0 < 0) i0 = 0; if (i1 > r->items.n - 1) i1 = r->items.n - 1;
  if (ca < 1) gfx_opacity_push(ca);
  prep_check(r); lift_fade(1 - melt); /* (no shadow or glass of its own over the trailer) */
  if (r->ngone) { float gk = (float)((app_now() - r->goneAt) / 0.38); if (gk >= 1) { r->ngone = 0; free(r->gone); r->gone = NULL; } else { gk = ease_apply(EASE_CSS_EASEOUT, gk); float s = 0.86f + 0.14f * (1 - gk); /* the ones taken out: fading and shrinking where they stood */
    for (int g = 0; g < r->ngone; g++) { float gx = row_x0(r) + r->goneIdx[g] * step - r->goneOff; if (rtl) gx = SB_W - gx - cw; if (gx > SB_W || gx + cw < 0) continue;
      gfx_opacity_push(1 - gk); gfx_scale_push(s, s, gx + cw / 2, cy + ch / 2); card_at(r, &r->gone[g], NULL, gx, cy, cw, ch, 0, 0, 1); gfx_scale_pop(); gfx_opacity_pop(); } } }
  float tk = 0, tL = 0, tT = 0, tW = 0, tH = 0, tdL = 0, tdR = 0, tDim = btr_card_any(); int ti = -1; /* a trailer in the poster: its card grown (tk), wherever the focus is now (it shrinks back where it is), the others making way, every other card a little dimmed */
  if (tDim > 0.001f && tr_can(r)) { const char *tid = btr_card_title(); if (tid[0]) for (int i = 0; i < r->items.n; i++) if (!strcmp(r->items.items[i].id, tid)) { ti = i; break; } }
  if (ti >= 0) { tk = tDim; float fx = row_x0(r) + ti * step - off; if (rtl) fx = SB_W - fx - cw; tr_full(r, fx, cy, &tL, &tT, &tW, &tH, &tdL, &tdR); }
  if (tk > 0) i1 = i1 + 3 < r->items.n - 1 ? i1 + 3 : r->items.n - 1; /* (the ones pushed along: drawn as they go) */
  for (int i = i0; i <= i1; i++) {
    float x = row_x0(r) + i * step - off; if (rtl) x = SB_W - x - cw; /* (the ones after one taken out glide back: move_x) */
    float mfa; x = move_x(r, i, x, step, &mfa);
    if (tk > 0 && i != ti) x += ((i > ti) != rtl ? tdR : tdL) * tk; /* (the ones on its right keep their gap to its right edge; on its left, to its left edge) */
    int load = near && i >= r->col - 2 && i < r->col + 9;
    hit_add(x, cy, cw, ch, card_focus, NULL, ri, i);
    if (i == ti || (active && i == r->col)) continue; /* the focused card is drawn last, over its neighbours as it grows (the trailer's card too) */
    if (mfa < 1) gfx_opacity_push(mfa); /* (a card new to the row fades in as the rest glide) */
    int hold; const CardPrep *cp = row_prep(r, i, load, &hold, NULL); unsigned long long lk = lift_key(r, i);
    float cr = badge(r) ? cw / 2 : CARD_R * RK(r); if (tDim > 0.001f) gfx_opacity_push(1 - 0.55f * tDim); /* (a trailer in a poster: the cards around it step back, the dark page through them) */ lift_begin(lk, 0, 0, x, cy, cw, ch, cr); /* (the one the focus just left settles back) */
    card_at(r, &r->items.items[i], cp, x, cy, cw, ch, !hold && (load || near), 0, 0);
    if (melt > 0.01f && mkRow == r && mkCol == i) playing_mark(x, cy, ch, melt); /* (the focus has moved on: it fades where it was) */
    lift_end(lk, x, cy, cw, ch, cr); if (tDim > 0.001f) gfx_opacity_pop();
    if (mfa < 1) gfx_opacity_pop();
  }
  if (ca < 1) gfx_opacity_pop();
  if (near) { row_prefetch(r, 0, i1 + 1, i1 + 6); row_prefetch(r, 1, i0 - 2, i0 - 1); }
  if (ti >= 0) { float x = row_x0(r) + ti * step - off; if (rtl) x = SB_W - x - cw;
    float gx = x + (tL - x) * tk, gy = cy + (tT - cy) * tk, gw = cw + (tW - cw) * tk, gh = ch + (tH - ch) * tk, cr = CARD_R * RK(r) * (1 + 0.15f * tk); /* the poster's rect easing into the card's */
    int hold; const CardPrep *cp = row_prep(r, ti, 1, &hold, NULL);
    if (tk < 0.999f) { gfx_opacity_push(1 - tk); card_at(r, &r->items.items[ti], cp, rtl ? gx + gw - cw : gx, cy, cw, ch, 1, active && r->col == ti, 0); gfx_opacity_pop(); } /* the poster fades as the card opens on its picture */
    gfx_shadow(gx, gy + 18, gw, gh, cr, 44, BLACK_A((int)(120 * tk))); /* (lifted a little off the row) */
    if (btr_card_closing()) { float va = (tk - 0.72f) / 0.28f; va = va < 0 ? 0 : va; gfx_rrect(gx, gy, gw, gh, cr, RGBA(18, 17, 26, (int)(240 * tk))); if (va > 0.001f) gfx_hole(gx, gy, gw, gh, cr, va); /* closing: the picture leaves at once (it can't follow a card that moves), dark glass closing into the poster */
      if (tk < 0.999f) { gfx_opacity_push(1 - tk); card_at(r, &r->items.items[ti], cp, rtl ? gx + gw - cw : gx, cy, cw, ch, 1, active && r->col == ti, 0); gfx_opacity_pop(); } }
    else gfx_hole(gx, gy, gw, gh, cr, tk); /* the video plane, placed at the full card, shows through */
    gfx_ring(gx, gy, gw, gh, cr, 1.5f, WHITE_A((int)(70 * tk)));
    if (active && r->col == ti) { float hp = app_hold_progress(); if (hp > 0) hold_trace_draw(gx, gy, gw, gh, cr, ease_apply(EASE_IN_OUT, hp)); } /* (held on the card its trailer plays in: the hold's trace round the card as it stands) */
  }
  if (active && r->col < r->items.n && r->col != ti) { float x = row_x0(r) + r->col * step - off; if (rtl) x = SB_W - x - cw; x = move_x(r, r->col, x, step, NULL);
    if (tk > 0) x += ((r->col > ti) != rtl ? tdR : tdL) * tk; /* (the focus moved on while the trailer's card shrinks back: this one makes way too) */
    int hold; const CardPrep *cp = row_prep(r, r->col, 1, &hold, NULL);
    float fa = ra * (1 - 0.15f * melt) * (1 - 0.55f * tDim); if (fa < 1) gfx_opacity_push(fa); /* the card whose trailer plays stays clear (.85) while the rest melts */
    float hp = app_hold_progress(); unsigned long long lk = lift_key(r, r->col);
    float cr = badge(r) ? cw / 2 : CARD_R * RK(r); lift_begin(lk, !ly, hp, x, cy, cw, ch, cr); /* (the layouts: no lift, a ring) */
    card_at(r, &r->items.items[r->col], cp, x, cy, cw, ch, 1, 1, 0);
    if (ED.rest.v > 0.003f && b->kind == 0) st_rest_ring(x, cy, cw, ch, cr, ly != 0); /* (the studio closing: its quiet ring growing back into the focus) */
    else if (ly) gfx_ring_out(x - 4, cy - 4, cw + 8, ch + 8, cr + 4, 5, WHITE_A(255)); /* (5 px of white, 4 clear of the art) */
    if (hp > 0) hold_trace_draw(x, cy, cw, ch, cr, ease_apply(EASE_IN_OUT, hp));
    if (btr_playing() && melt > 0.9f) { mkRow = r; mkCol = r->col; } /* the card whose trailer plays: the mark stays on it, and goes with it */
    if (melt > 0.01f && mkRow == r && mkCol == r->col) playing_mark(x, cy, ch, melt);
    lift_end(lk, x, cy, cw, ch, cr);
    if (fa < 1) gfx_opacity_pop(); }
  else if (b->kind == 0 && ED.on && ri == b->rowIdx && r->col < r->items.n && r->col != ti) { float x = row_x0(r) + r->col * step - off; if (rtl) x = SB_W - x - cw; x = move_x(r, r->col, x, step, NULL); /* the studio open: Home's focus resting on its card (one clear focus on screen: the studio's) */
    if (tk > 0) x += ((r->col > ti) != rtl ? tdR : tdL) * tk; st_rest_ring(x, cy, cw, ch, badge(r) ? cw / 2 : CARD_R * RK(r), ly != 0); }
  lift_fade(1);
  gfx_offset_pop();
}
static void studio_draw(Board *b);
/* ---- the layouts' pages ---- */
static float lay_k(void) { return home_cardk(home_ka()); } /* (Home's card size) */
static int row_on(const Board *b, int i) { return i >= 0 && i < b->n && !b->rows[i].hidden && !b->rows[i].shelved; }
static float uf_stage_top(void) { return 150 - BL(30 * lay_k()); } /* Unfold: the stage row's top (its title's baseline on 150, its cards from 170) */
/* Unfold: row j's top as drawn, stacked from the row holding the page (its top on LS.ufA) with every row's height as it is now */
static float uf_top(Board *b, int j) {
  int a = LS.ufRow; float y = LS.ufA.v; if (a < 0 || a >= b->n) { a = first_visible_row(b, 0, 1); y = uf_stage_top(); } if (a < 0) return 0;
  if (j >= a) { for (int i = a; i < j; i++) if (row_on(b, i)) y += row_h(&b->rows[i]); }
  else for (int i = j; i < a; i++) if (row_on(b, i)) y -= row_h(&b->rows[i]);
  return y; }
/* where row i's top stands now (Cinema: its shelf) */
static float lay_row_top(Board *b, int i) { int ly = style_shown();
  if (ly == LY_CINEMA) return ci_base() - BL(30 * lay_k());
  return uf_top(b, i); }
/* Unfold: card i of a row as drawn now. How far it is open (the unit is at fc: a whole column, or between two as it goes
   from one card to the next, the one closing as the other opens: together they always take one unit's room, so nothing
   else in the row moves), and its leading edge counted from the screen's (the cards after the unit pushed along by what
   it has grown) */
static float uf_e(const Row *r, int i) { float d = fabsf(i - r->fc.v); return d >= 1 ? 0 : (1 - d) * clampf(r->uk.v, 0, 1); }
static float uf_x(const Row *r, int i) { float k = RK(r); return 48 + (i - r->off.v / step_of(r)) * uf_step(r) + (UF_UW - uf_w(r)) * k * uf_u(r) * clampf(i - r->fc.v, 0, 1); }
/* a card gone past the leading margin (the row scrolled): it fades out as it goes under, none left by a whole step: never
   a sliver of a card in the margin */
static float uf_edge(const Row *r, int i) { float x = uf_x(r, i); return x >= 48 ? 1 : 1 - sstep(0.05f, 0.85f, (48 - x) / uf_step(r)); }
/* its unit (x, w, h: as drawn now, mirrored for right-to-left; returns how far open): it grows from the card's own leading
   top corner, as tall as the band (the band grows to 360 with it: a unit never reaches past its row's foot onto the next
   row's title while the row opens or folds) */
static float uf_unit_rect(const Row *r, int i, float *x, float *w, float *h) { float k = RK(r), cw = uf_w(r) * k, ch = uf_h(r) * k, u = uf_e(r, i), lx = uf_x(r, i);
  *w = cw + (UF_UW * k - cw) * u; *h = ch; *x = app_rtl() ? SB_W - lx - *w : lx; return u; }
/* the focused unit's art, once it has settled where it is */
static int uf_art_rect(Board *b, float *x, float *y, float *w, float *h) {
  int i = LS.ufRow; if (b->kind != 0 || style_shown() != LY_UNFOLD || !row_on(b, i) || i != b->rowIdx) return 0; Row *r = &b->rows[i]; if (r->uk.v < 0.98f || r->uk.to < 1 || fabsf(r->fc.v - r->col) > 0.02f || r->col >= r->items.n) return 0;
  float ux, uw, uh, cy = uf_top(b, i) + cards_dy(r); uf_unit_rect(r, r->col, &ux, &uw, &uh); float aw = uh * UF_AW / UF_SH; *x = app_rtl() ? ux + uw - aw : ux; *y = cy; *w = aw; *h = uh; return 1; }
static void lay_tick(Board *b, float dt) {
  int ly = style_shown(); double now = app_now();
  for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; if (r->closing) { float k = (float)((now - r->closeAt) / 0.45); if (k >= 1) { r->closing = 0; r->hidden = 1; r->hk = 1; } else r->hk = 1 - ease_apply(EASE_CSS_EASE, k); }
    else if (r->opening) { float k = (float)((now - r->openAt) / 0.45); if (k >= 1) { r->opening = 0; r->hk = 1; } else r->hk = ease_apply(EASE_CSS_EASE, k); }
    tween_tick(&r->off, dt); focus_tick(&r->pop, dt); nudge_tick(&r->nudge, dt);
    if (r->closing) tween_to(&r->a, 0, 0.4f, EASE_CSS_EASEOUT); else tween_to(&r->a, 1, 0.28f, EASE_CSS_EASE); tween_tick(&r->a, dt); }
  tween_set(&b->hostY, 0);
  int base = b->ptrHold ? b->holdRow : b->rowIdx; if (!row_on(b, base)) base = first_visible_row(b, base > 0 ? base : 0, 1); if (base < 0) base = first_visible_row(b, 0, 1);
  int ov = b->kind == 0 && ED.arr; /* (Arrange rows: every row resting, none open) */
  if (ly == LY_CINEMA) { /* the shelf: the focused row; a new one swaps in (the old one rising out, 0.16 s) */
    const char *key = base >= 0 ? b->rows[base].title : "";
    if (base != LS.ciRow) { int same = LS.ciRow >= 0 && !strcmp(LS.ciKey, key); /* (the rows made again: the same row at another place) */
      if (!same && LS.ciRow >= 0 && LS.ciRow < b->n && base >= 0 && !LS.snap) { LS.ciFrom = LS.ciRow; LS.ciDir = base > LS.ciRow ? 1 : -1; LS.ciAt = now; } else LS.ciFrom = -1;
      LS.ciRow = base; snprintf(LS.ciKey, sizeof LS.ciKey, "%s", key); } }
  else if (ly == LY_UNFOLD) { /* the focused row's card opens on the stage (170), the one it leaves folds; the page moves with them */
    int stage = ov ? -1 : base, run = LS.ufA.on && !LS.snap; /* (run: a row change while the last one still glides) */
    for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; float t = i == stage ? 1 : 0;
      if (!r->ukSet || LS.snap || (t > 0 && r->uk.v < 0.02f)) tween_set(&r->fc, (float)r->col); /* (a row opening: its card opens where it is) */
      else if (t > 0 && r->fc.to != (float)r->col) tween_to(&r->fc, (float)r->col, UF_T_COL, r->off.on && r->off.t <= dt * 1.5f ? r->off.ease : UF_EASE(r->fc.on || r->off.on)); /* (along the row: the unit goes to the next card, on the curve its row's scroll just took) */
      if (!r->ukSet || LS.snap) { tween_set(&r->uk, t); r->ukSet = 1; } else if (r->uk.to != t) tween_to(&r->uk, t, UF_T_ROW, UF_EASE(run)); }
    float tgt = uf_stage_top();
    if (stage >= 0 && (stage != LS.ufRow || LS.snap)) { float at = LS.ufRow >= 0 && !LS.snap ? uf_top(b, stage) : tgt; tween_set(&LS.ufA, at); if (at != tgt) tween_to(&LS.ufA, tgt, UF_T_ROW, UF_EASE(run)); LS.ufRow = stage; LS.ufCol = b->rows[stage].col; LS.ufDir = 0; LS.ufAt = now; }
    else if (stage >= 0 && LS.ufA.to != tgt) tween_to(&LS.ufA, tgt, UF_T_ROW, UF_EASE(run));
    if (stage >= 0 && b->rows[stage].col != LS.ufCol) { LS.ufDir = b->rows[stage].col > LS.ufCol ? 1 : -1; LS.ufCol = b->rows[stage].col; LS.ufAt = now; }
    for (int i = 0; i < b->n; i++) { tween_tick(&b->rows[i].uk, dt); tween_tick(&b->rows[i].fc, dt); } tween_tick(&LS.ufA, dt); uf_frost_tick(); }
  LS.snap = 0; }
/* a tab switch: each row in view rises 28 px and fades in, 50 ms after the one above (0.32 s each, the glide's curve) */
static float tab_in(Board *b, int vis, float *rdy) { *rdy = 0; if (!b->fade.on) return 1; float t = (timer_x(&b->fade) * 0.5f - 0.05f * (vis < 4 ? vis : 4)) / 0.38f, rk = ease_apply(EASE_CSS_EASEOUT, t < 0 ? 0 : t > 1 ? 1 : t); *rdy = 28 * (1 - rk); return rk; }
static void row_put(Board *b, Row *r, int i, float y, float a, int vis) { float rdy, rk = tab_in(b, vis, &rdy); if (rdy > 0.01f) gfx_offset_push(0, rdy); row_draw(b, r, i, y, abs(i - b->rowIdx) <= 3, a * rk * r->a.v); if (rdy > 0.01f) gfx_offset_pop(); }
static void row_ahead(Board *b, Row *r, int i) { if (abs(i - b->rowIdx) <= 2) { int c0 = (int)(r->off.v / step_of(r)); row_prefetch(r, 2, c0 - 1, c0 + 7); } } /* off screen but one or two presses away */
/* Cinema: the veils over its art (from the words' side over 1150 px, from the foot over 650 to the page's colour, 130 under
   the bar); its shelf, the row leaving it, where it is among the rows and the next row's name */
static void ci_veils(float a) { if (a <= 0.003f) return; uint32_t pg = PAGE & 0x00ffffffu; float m = 1 - 0.5f * btr_melt(); int rtl = app_rtl();
  uint32_t v0 = pg | ((uint32_t)(224 * a * m) << 24); if (!rtl) gfx_rrect_h(0, 0, 1150, SB_H, 0, v0, pg); else gfx_rrect_h(SB_W - 1150, 0, 1150, SB_H, 0, pg, v0);
  gfx_rrect_v(0, 430, SB_W, SB_H - 430, 0, pg, pg | ((uint32_t)(255 * a) << 24)); gfx_rrect_v(0, 0, SB_W, 130, 0, BLACK_A((int)(128 * a)), BLACK_A(0)); }
static void ci_draw(Board *b, float A) {
  double now = app_now(); float k = lay_k(), base = ci_base(), top = base - BL(30 * k), t = (float)(now - LS.ciAt); int rtl = app_rtl();
  int fr = LS.ciFrom, ci = LS.ciRow; float ko = fr >= 0 ? clampf(t / 0.16f, 0, 1) : 1, ki = fr >= 0 ? ease_apply(EASE_CSS_EASEOUT, clampf(t / 0.32f, 0, 1)) : 1;
  if (fr >= 0 && ko >= 1 && ki >= 1) LS.ciFrom = fr = -1;
  if (row_on(b, fr) && ko < 1) { gfx_offset_push(0, -40 * LS.ciDir * ease_apply(EASE_CSS_EASEOUT, ko)); row_draw(b, &b->rows[fr], fr, top, 1, A * (1 - ko)); gfx_offset_pop(); }
  if (row_on(b, ci)) { Row *r = &b->rows[ci]; gfx_offset_push(0, 40 * LS.ciDir * (1 - ki)); row_put(b, r, ci, top, A * ki, 0); gfx_offset_pop(); }
  for (int i = 0; i < b->n; i++) if (i != ci && row_on(b, i)) row_ahead(b, &b->rows[i], i);
  if (!row_on(b, ci) || A * ki <= 0.003f) return;
  float ma = A * ki * (1 - 0.6f * btr_melt()); gfx_opacity_push(ma);
  /* where the shelf is among Home's rows: a column of dots on the screen's far edge, centred on the picture above the
     shelf (clear of the cards and of the channel preview's box), one per row, the shelf's row a tall pill. The pill glides
     from dot to dot with the shelf (each dot grows as it comes near, its neighbours make way); with many rows the column
     keeps nine in view round the pill, the ones at its ends smaller and fading. No words: Cinema's rows are named on the
     shelf's title and under it. */
  int n = 0, cur = -1; for (int i = 0; i < b->n; i++) if (row_on(b, i)) { if (i == ci) cur = n; n++; }
  { static Tween dk; static int set; if (!set || n < 2) { tween_set(&dk, (float)(cur > 0 ? cur : 0)); set = n >= 2; } else if (dk.to != (float)cur && cur >= 0) tween_to(&dk, (float)cur, 0.3f, EASE_SNAP); tween_tick(&dk, app_dt());
    if (n > 1 && cur >= 0 && !editing(b)) { float dw = 11, pitch = 25, grow = 36, ym = (120 + ci_base() - 90) / 2, cx = rtl ? 30 : SB_W - 30;
      for (int i = 0; i < n; i++) { float d = i - dk.v, ad = fabsf(d); if (ad > 5.5f) continue;
        float e = clampf(1 - ad, 0, 1), end = clampf(ad - 3.5f, 0, 2) / 2, sz = dw * (1 - 0.45f * end), h = sz + grow * e, y = ym + d * pitch + clampf(d, -1, 1) * grow / 2;
        uint32_t c = col_mix(WHITE_A(95), WHITE_A(250), e); gfx_opacity_push(1 - end);
        gfx_rrect(cx - sz / 2, y - h / 2, sz, h, sz / 2, c); gfx_opacity_pop(); } } }
  /* the next row: its name low on the screen, quiet, a chevron after it */
  int nx = first_visible_row(b, ci + 1, 1); if (nx >= 0) { const char *nm = T(b->rows[nx].title); float ty = 1048 - BL(26), tw = text_draw(nm, rtl ? SB_W - 48 : 48, ty, 26, 600, WHITE_A(115), 0, 900, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
    float cx = rtl ? SB_W - 48 - tw - 22 : 48 + tw + 22; gfx_scale_push(1.35f, 1.35f, cx, 1048 - 9); chev_draw(cx, 1048 - 9, -0.5f, 0, WHITE_A(115)); gfx_scale_pop(); }
  gfx_opacity_pop(); }
/* Unfold: every row in its place (under the bar; a row folding away fades in its last 80 px going under it) */
static void uf_draw(Board *b, float A) {
  int f0 = first_visible_row(b, 0, 1); if (f0 < 0) return; float clipTop = 90, y = uf_top(b, f0); int vis = 0;
  gfx_clip_push(0, clipTop, SB_W, SB_H - clipTop);
  for (int i = f0; i < b->n; i++) { Row *r = &b->rows[i]; if (!row_on(b, i)) continue; float h = row_h(r), cb = y + cards_dy(r) + card_h(r) + (r->round ? UF_NAMES * RK(r) * (1 - clampf(r->uk.v * 2, 0, 1)) : 0); /* (a live row's foot: under its badges' names, which fade with it, never left floating under the bar) */
    if (y < SB_H && cb > clipTop) { float fa = clampf((cb - clipTop) / 80, 0, 1); if (fa > 0.003f) row_put(b, r, i, y, A * fa, vis++); }
    else row_ahead(b, r, i);
    y += h; }
  gfx_clip_pop(); }
enum { C_LAYOUT, C_COLOUR, C_TRAILERS, C_ROWS, C_SPOILERS, C_CLOCK, C_SAVER, C_APPLY, NCATS }; /* (Apply: the rail's last stop, OK there closes it all kept) */ /* (the studio's stops: its code is further down) */
/* Unfold: the flat page and one soft glow (one quad), both in the theme's colour: a chosen accent's own; with a dynamic one
   (From the logo / From the artwork) the focused title's, from its logo or its artwork as that setting says, gliding to the
   next title's in about half a second (a channel, or a title whose colours are still worked out: the accent as it is) */
static float ltK; /* (the glow as last drawn: the top bar's glass bakes it in, board_glass_under) */
static uint32_t lay_theme(Board *b) {
  static uint32_t want = 0xff3a3550u; static double at; static unsigned fr = ~0u; if (fr == gfx_frame()) return ltNow; fr = gfx_frame(); /* (asked more than once a frame: moved once) */
  const Item *it = b->heroSet ? &b->viewIt : NULL; double t = app_now(); float dt = at > 0 ? (float)(t - at) : 0; at = t; if (dt > 0.1f) dt = 0.1f;
  int dyn = accent_dynamic() && !(b->kind == 0 && ED.on && ED.cat == C_COLOUR); uint32_t c[4], l[4]; /* (the studio's Colour stop: the accent itself, which previews each choice) */
  if (dyn && it && it->id[0] && !live_type(it->type) && strcmp(it->id, LIVE_ALL_ID)) { char pu[512], lu[512];
    if (accent_tints(it->id, sb_poster_of(it, pu, sizeof pu), sb_logo_of(it, lu, sizeof lu), c, l, NULL) == 1) want = (strcmp(store_get("accent", "graphite"), "logo") ? c[0] : l[0]) | 0xff000000u; }
  else want = ACC | 0xff000000u;
  ltNow = col_mix(ltNow, want, fminf(1, dt * (dyn ? 3.5f : 12))); return ltNow; } /* (a chosen accent already fades by itself: followed closely) */
static void lay_tint(Board *b, float a) {
  uint32_t now = lay_theme(b); float k = a * (1 - btr_melt()); ltK = k; if (k <= 0.003f) return;
  float cx = SB_W * 0.25f, cy = SB_H * 0.3f; if (app_rtl()) cx = SB_W - cx;
  gfx_alpha_tex(gfx_radial_tex(), cx - 1700, cy - 1000, 3400, 2000, col_alpha(now, 0.46f * k)); }
static void lay_backdrop(Board *b) { int ly = style_shown(); if (ly == LY_CINEMA) ci_veils(hs_k()); else lay_tint(b, hs_k()); }
/* the top bar's glass and the studio's: what Home's layout draws over the backdrop (Cinema's veils, Unfold's glow), drawn
   into the glass's own picture of the page (core/app.c lg_bake) so the pills take the colour really behind them; and a
   signature of it, which changes whenever that does (the bake is made again then, not every frame) */
void board_glass_under(void) { if (SCR != SCR_HOME || !style_shown()) return; lay_backdrop(&boards[0]); }
unsigned board_glass_sig(void) { if (SCR != SCR_HOME) return 0; int ly = style_shown(); if (!ly) return 1;
  unsigned h = 2166136261u; uint32_t c = ltNow; unsigned q[5] = { (unsigned)ly, (unsigned)(hs_k() * 24), (unsigned)(btr_melt() * 24), ly == LY_UNFOLD ? (c & 0xf8f8f8u) : 0, ly == LY_UNFOLD ? (unsigned)(ltK * 24) : 0 };
  for (int i = 0; i < 5; i++) h = (h ^ q[i]) * 16777619u; return h | 2; }
static void lay_rows_draw(Board *b) { int ly = style_shown(); float A = hs_k(); if (ly == LY_CINEMA) ci_draw(b, A); else uf_draw(b, A); }
/* Unfold's row: the compact cards (posters 150x225, 16:9 300x169, badges 120 with their names), the row's title at
   60%. The focused row (u: how far it has grown) has its title white with "n / N" at the far end and is one band 360
   high: every card in it as tall as the unit (posters 240x360, 16:9 cards 480x360 with their landscape picture cover-cropped, a live row's badges 240x360 tiles),
   20 apart, nothing under them. Its focused card is open right where it stands: the unit (1180x360: art, then the
   frosted panel with its words), grown from the card's own leading top corner, the cards after it moved along by what
   it grew.

   Its motion: the focus moves, and what it lands on opens in place. One curve for everything that changes place or size,
   EASE_EMPH (.2,0,0,1): a soft first step (no jump on the frame after the key, which a slow TV shows as a jerk), most of
   the way in the first third, a short settle; fades are short and plain. A move that starts while the last one still
   runs takes EASE_OUT from where things are (UF_EASE): it carries on at speed, so a held key or quick presses never
   stop and go, and nothing waits its turn.
   Left / Right (0.27 s): the unit goes to the next card. The card landed on opens where it is while the one left closes
     back to its card, on the same clock: between them they always take one unit's room, so the far edges hold still and
     no other card moves. Each has its own picture (the poster the card showed at its leading edge, its backdrop and
     frost fading in over it, 0.24 s). The row itself scrolls only when the unit would leave the margins (posters: the
     unit at places 0..2, a card kept in view before it; a 16:9 row: first or second; uf_slots), then by one card on the
     same curve and clock as the unit. A card scrolled past the leading margin fades out as it goes under it: at rest
     never a sliver there (uf_edge). The outline is on the card landed on from its first frame (on the card itself until
     its unit is there); the words of the one left are gone in 0.12 s and the new ones come last but soon (0.14 s after a
     single press, a 0.17 s fade from the side of the move, 16 px: there as the unit settles).
   Down / Up (0.34 s, one clock): the row arrived at grows to the band and opens the card nearest where the unit stood
     (uf_carry), the row left shrinks back to compact cards with its unit closing into its card, its words gone in its
     first 0.12 s, and the page glides so the focused row's cards start on y 170; every other row hangs from it: one
     glide, no second movement. A 16:9 or live row hands its compact cards over to the grown ones half way (a short
     fade in place, same box). The unit's words come last: a fade rising 10 px.
   The cost over a still row: a few additions per card (uf_x) and at most two units drawn while one closes. */
#define UF_NART 4
static ArtX ufArt[UF_NART]; static int ufArtRow[UF_NART] = { -1, -1, -1, -1 }, ufArtCol[UF_NART]; /* (the card each slot's art belongs to: the units open, opening or closing) */
static ArtX *uf_art(Board *b, int ri, int ci) { int k = -1; float lo = 2; for (int q = 0; q < UF_NART; q++) if (ufArtRow[q] == ri && ufArtCol[q] == ci) return &ufArt[q];
  for (int q = 0; q < UF_NART; q++) { float o = ufArtRow[q] >= 0 && ufArtRow[q] < b->n ? uf_e(&b->rows[ufArtRow[q]], ufArtCol[q]) : -1; if (o < lo) { lo = o; k = q; } } /* (the slot of the card least open: one long closed, never one on screen) */
  ufArtRow[k] = ri; ufArtCol[k] = ci; memset(&ufArt[k], 0, sizeof ufArt[k]); return &ufArt[k]; } /* (a card's own: opening, its unit never shows another's picture first) */
static float artx_k(const ArtX *A, float dur) { return A->at ? clampf((float)((app_now() - A->at) / dur), 0, 1) : 0; }
/* the unit's frost: the title's own picture out of focus, carrying on behind its words. Made once per title, small (96x54,
   four blur passes), in the tick before anything is drawn; each frame it is one stretched quad and a short one melting
   the picture into it. Twelve are kept (the units open, opening or closing, a poster's and then its backdrop's, and the
   ones a key away: ufWant); none when the TV cannot draw into a texture (the unit then keeps a plain panel in the theme's
   dark). The ones a key away are made while the remote rests (hero_ahead names them, one a frame like any other), so a
   unit opening in another row or beside this one has its glass from its first frame: never the plain panel first and the
   frost coming in over it a moment later while the page still glides */
#define UF_FW 96
#define UF_FH 54
typedef struct { GfxTarget t; char url[512]; int w, h, ok; unsigned used; double at; } UfFrost;
#define UF_NF 24 /* (96x54 each, 20 KB: room for every unit on screen, its poster's and its backdrop's, and the six a key away, so none is let go and made again, fading in a second time) */
#define UF_NW_ 6
static UfFrost ufF[UF_NF]; static GfxTarget ufFs[2]; static int ufFBroken;
static struct { char url[512]; int w, h; } ufWant[UF_NW_]; static int ufWantN; /* (the frosts a key away, named by hero_ahead) */
static UfFrost *uf_frost_slot(const char *url, int w, int h) { UfFrost *f = NULL, *old = &ufF[0];
  for (int i = 0; i < UF_NF; i++) { if (!strcmp(ufF[i].url, url)) { f = &ufF[i]; break; } if (ufF[i].used < old->used) old = &ufF[i]; }
  if (!f) { f = old; snprintf(f->url, sizeof f->url, "%s", url); f->w = w; f->h = h; f->ok = 0; }
  f->used = gfx_frame(); return f; }
static GLuint uf_frost(const char *url, int w, int h, float *a) {
  *a = 0; if (ufFBroken || !url || !*url) return 0; UfFrost *f = uf_frost_slot(url, w, h);
  if (!f->ok) return 0; *a = sstep(0, 1, (float)((app_now() - f->at) / 0.3)); return f->t.tex; } /* (one made late, the remote not resting first: it comes in once, eased, over the plain panel) */
/* one already made, not asked for when it is not (the glass a unit had a moment ago, kept under the new one while it comes) */
static GLuint uf_frost_peek(const char *url, float *a) { *a = 0; if (ufFBroken || !url || !*url) return 0; for (int i = 0; i < UF_NF; i++) if (ufF[i].ok && !strcmp(ufF[i].url, url)) { ufF[i].used = gfx_frame(); *a = sstep(0, 1, (float)((app_now() - ufF[i].at) / 0.3)); return ufF[i].t.tex; } return 0; }
static void uf_frost_want(const char *url, int w, int h) { if (!url || !*url || ufWantN >= UF_NW_) return; for (int i = 0; i < ufWantN; i++) if (!strcmp(ufWant[i].url, url)) return;
  snprintf(ufWant[ufWantN].url, sizeof ufWant[0].url, "%s", url); ufWant[ufWantN].w = w; ufWant[ufWantN].h = h; ufWantN++; }
static void uf_frost_tick(void) { if (ufFBroken) return;
  for (int i = 0; i < ufWantN; i++) uf_frost_slot(ufWant[i].url, ufWant[i].w, ufWant[i].h); /* (kept, and made below when their pictures are in) */
  for (int i = 0; i < UF_NF; i++) { UfFrost *f = &ufF[i]; if (!f->url[0] || f->ok || gfx_frame() - f->used > 2) continue;
    float asp = 0; GLuint t; if (f->w == (int)UF_SW && f->h == (int)UF_SH) { t = img_shaped_loaded(f->url, f->w, f->h, CARD_R, 0) ? img_get_shaped(f->url, f->w, f->h, CARD_R, 0) : 0; asp = UF_SW / UF_SH; } /* (a poster's, from the picture its card already shows: made the frame after it is asked for) */ else t = img_get(f->url, f->w, f->h, &asp); if (!t || asp <= 0) continue;
    if ((!ufFs[0].fbo && (!gfx_target_create(&ufFs[0], UF_FW, UF_FH) || !gfx_target_create(&ufFs[1], UF_FW, UF_FH))) || (!f->t.fbo && !gfx_target_create(&f->t, UF_FW, UF_FH))) { ufFBroken = 1; return; }
    gfx_target_begin(&ufFs[0], 0xff000000u); art_cover(t, asp, 0, 0, SB_W, SB_H, 0, 0.5f, WHITE_A(255)); gfx_target_end();
    gfx_blur_pass(&ufFs[1], ufFs[0].tex, UF_FW, UF_FH, 0, 1.0f); gfx_blur_pass(&ufFs[0], ufFs[1].tex, UF_FW, UF_FH, 1, 1.0f);
    gfx_blur_pass(&ufFs[1], ufFs[0].tex, UF_FW, UF_FH, 0, 2.5f); gfx_blur_pass(&f->t, ufFs[1].tex, UF_FW, UF_FH, 1, 2.5f);
    f->ok = 1; f->at = app_now(); return; } } /* (one a frame at most) */
static void uf_frost_free(void) { ufWantN = 0; if (!ufFs[0].fbo && !ufF[0].url[0]) return; for (int i = 0; i < UF_NF; i++) { if (ufF[i].t.fbo) gfx_target_free(&ufF[i].t); memset(&ufF[i], 0, sizeof ufF[i]); } for (int i = 0; i < 2; i++) if (ufFs[i].fbo) gfx_target_free(&ufFs[i]); }
/* the frost from the art's inner edge to the unit's far end, and over the art's last fw before it, where the picture (or
   its trailer) melts into it. It carries on from the picture's own edge, turned round (out of focus nobody can tell): the
   colours either side of the seam are the same ones. Dimmed for the words (UF_DIM of its light) */
#define UF_DIM 0.40f
/* a melt from nothing to c across w (rev: from c to nothing), eased in four steps: a straight ramp ends in a line the eye
   sees (where it stops changing); eased, the picture goes into the glass with no edge anywhere. t: a picture (u0..u1 of
   it), or 0 for plain colour */
static void uf_ramp(GLuint t, float x, float y, float w, float h, uint32_t c, float u0, float u1, int rev) {
  static const float K[5] = { 0, 0.15625f, 0.5f, 0.84375f, 1 }; if (w <= 0.5f) return;
  for (int i = 0; i < 4; i++) { float a0 = rev ? K[4 - i] : K[i], a1 = rev ? K[3 - i] : K[i + 1], x0 = x + w * i / 4; uint32_t c0 = col_alpha(c, a0), c1 = col_alpha(c, a1);
    if (t) gfx_image_h(t, x0, y, w / 4, h, 0, c0, c1, u0 + (u1 - u0) * i / 4, 1, u0 + (u1 - u0) * (i + 1) / 4, 0); else gfx_rrect_h(x0, y, w / 4, h, 0, c0, c1); } }
#define UF_FSPAN 0.30f /* how much of the picture's width (from its edge) the glass beside it carries on, stretched across it */
static float ufPwF; /* the glass's width once its unit is open (set by uf_unit): the glass is laid out for it and uncovered as the unit opens, never stretched along with it */
static void uf_frost_draw(GLuint ft, float ax, float aw, float ux, float uw, float cy, float uh, float R, float fw, float a, int rtl) {
  if (!ft || a <= 0.003f) return; float g = 255 * UF_DIM, tr = (float)((ltNow >> 16) & 255), tg = (float)((ltNow >> 8) & 255), tb = (float)(ltNow & 255), tm = fmaxf(fmaxf(tr, tg), fmaxf(tb, 1)); /* (the glass a touch in the theme's colour, as the plain panel is: every title's glass of one family) */
  uint32_t T1 = RGBA((int)(g * (0.86f + 0.14f * tr / tm)), (int)(g * (0.86f + 0.14f * tg / tm)), (int)(g * (0.86f + 0.14f * tb / tm)), (int)(255 * a + 0.5f));
  /* the glass carries on the picture's own edge, slowly (the last UF_FSPAN of it stretched across): at the seam both sides
     are the same colours and nothing turns back on itself (a mirrored picture made a dark valley at the seam where its
     edge is dark) */
  if (!rtl) { float xs = ax + aw, pw = ux + uw - xs; uf_ramp(ft, xs - fw, cy, fw, uh, T1, 1 - fw / aw, 1, 0);
    if (pw > 0.5f) { float F = ufPwF > pw ? ufPwF : pw, du = UF_FSPAN / F; gfx_clip_push(xs, cy, pw, uh); gfx_image(ft, xs - R, cy, pw + R, uh, R, T1, 1 + R * du, 1, 1 - UF_FSPAN * pw / F, 0); gfx_clip_pop(); } }
  else { float xs = ax, pw = xs - ux; uf_ramp(ft, xs, cy, fw, uh, T1, 0, fw / aw, 1);
    if (pw > 0.5f) { float F = ufPwF > pw ? ufPwF : pw, du = UF_FSPAN / F; gfx_clip_push(ux, cy, pw, uh); gfx_image(ft, ux, cy, pw + R, uh, R, T1, UF_FSPAN * pw / F, 1, -R * du, 0); gfx_clip_pop(); } } }
/* the unit's plain panel (a channel's, All channels'; a title's while its frost is made, or on a TV without one): the
   theme's colour, deep */
static uint32_t uf_panel(Board *b) { return col_mix(0xff14151bu, lay_theme(b), 0.15f); }
/* a picture coming in: since when it has been there (it fades in, UF_ART_T; one already loaded when first asked for is
   there at once) */
typedef struct { char url[512]; int w; double at; unsigned used; } UfSeen; static UfSeen ufSeen[8];
static GLuint uf_pic(const char *url, int w, int h, float *asp, float *k) {
  UfSeen *e = NULL, *old = &ufSeen[0]; int fresh = 0; *k = 0;
  for (int i = 0; i < 8; i++) { if (ufSeen[i].w == w && !strcmp(ufSeen[i].url, url)) { e = &ufSeen[i]; break; } if (ufSeen[i].used < old->used) old = &ufSeen[i]; }
  if (!e) { e = old; snprintf(e->url, sizeof e->url, "%s", url); e->w = w; e->at = 0; fresh = 1; }
  e->used = gfx_frame(); GLuint t = img_get(url, w, h, asp); if (t && !e->at) e->at = fresh ? app_now() - 1 : app_now();
  if (e->at) *k = clampf((float)((app_now() - e->at) / UF_ART_T), 0, 1); return t; }
/* a title's own landscape picture (none: an addon's title with a poster alone, which is never cropped into a 16:9 box) */
static int uf_land(const Item *it, char *bu, size_t cap) { bu[0] = 0; if (!it->background[0] && !sb_is_imdb(it->id)) { if (it->shape == 1 && it->poster[0]) { snprintf(bu, cap, "%s", it->poster); return 1; } return 0; } /* (#116: no backdrop, the addon's own 16:9 art) */ sb_bg_mid(it, bu, cap); return bu[0] != 0; }
/* a box filled with a title's poster out of focus (its frost: uf_frost), dimmed: what stands behind its poster while its
   landscape picture loads, or for good when it has none. 0: not made yet */
static int uf_blur_fill(const char *pu, int card, float x, float y, float w, float h, float R, float dim, float a) { float fa = 0; GLuint ft = card ? uf_frost(pu, (int)UF_SW, (int)UF_SH, &fa) : uf_frost(pu, 342, 513, &fa); /* (card: a poster row's, from its card's picture) */ if (!ft || fa * a <= 0.003f) return 0;
  int g = (int)(255 * dim); gfx_image(ft, x, y, w, h, R, RGBA(g, g, g + 4, (int)(255 * fa * a + 0.5f)), 0, 1, 1, 0); return fa >= 1; }
/* a 16:9 row's card grown to the band (Continue Watching, Upcoming): its landscape picture cover-cropped to the card as it
   is now (never stretched; the picture made at 640x360, over the compact card's small one while it loads), a title with a
   poster alone its poster whole on its own blur; then what the compact card says, at the same sizes: its name, the time
   left in its chip, the line of how far it has been watched */
static void uf_wide_card(const Item *it, const CardPrep *cp, float X, float cy, float cw, float ch) {
  float s = ch / UF_SH, W = cw / s, H = UF_SH; int rtl = app_rtl(); char bu[512], pu[512]; if (s <= 0.01f) return;
  gfx_scale_push(s, s, X, cy); gfx_rrect(X, cy, W, H, CARD_R, RGB(0x1c, 0x1f, 0x28));
  if (uf_land(it, bu, sizeof bu)) { float asp = 0, k = 0; GLuint t = uf_pic(bu, 640, 360, &asp, &k);
    if (k < 1 && cp && cp->art[0] && img_shaped_loaded(cp->art, (int)UF_WW, (int)UF_WH, CARD_R, 1)) { GLuint st = img_get_shaped(cp->art, (int)UF_WW, (int)UF_WH, CARD_R, 1); if (st) art_cover(st, UF_WW / UF_WH, X, cy, W, H, CARD_R, 0.5f, WHITE_A(255)); } /* (as bright as the compact card: the bigger one fades in over it with no dip) */
    if (t && k > 0 && asp > 0) art_cover(t, asp, X, cy, W, H, CARD_R, 0.5f, WHITE_A((int)(255 * k))); }
  else { sb_poster_of(it, pu, sizeof pu); float asp = 0; uf_blur_fill(pu, 0, X, cy, W, H, CARD_R, 0.55f, 1); GLuint t = pu[0] ? img_get(pu, 342, 513, &asp) : 0;
    if (t && asp > 0) { float ph = H, pw = ph * asp; if (pw > W) { pw = W; ph = pw / asp; } gfx_image(t, X + (W - pw) / 2, cy + (H - ph) / 2, pw, ph, 0, WHITE_A(255), 0, 0, 1, 1); } }
  if (cp && cp->cat) card_marks(it, rtl ? X + 12 : X + W - 12 - 42, cy + 12, rtl ? 1 : -1); /* (a landscape catalog's card keeps its marks as it grows: #116) */
  if (cp && !cp->cat) { float lh = text_line_height(26), gh = 40 + lh + 26; /* (a landscape catalog's card: no name over it, as its compact card: #116) */
    gfx_rrect_v(X, cy + H - gh, W, gh, CARD_R, BLACK_A(0), BLACK_A(224));
    text_draw(cp->lbl, rtl ? X + W - 16 : X + 16, cy + H - 28 - lh, 26, 600, WHITE_A(255), 0, UF_NW - 32, ALIGN_START); /* (one width while the card grows: one picture of its name, made once) */
    if (cp->left[0]) { float tw = cp->leftW, th = 10 + text_line_height(22), bx = rtl ? X + 12 : X + W - 12 - tw; gfx_rrect(bx, cy + 12, tw, th, 11, RGBA(12, 11, 17, 199)); text_draw(cp->left, bx + 13, cy + 12 + 5, 22, 700, WHITE_A(255), 0.2f, 0, ALIGN_LEFT); }
    if (it->progress > 0) { float bw = W - 32, pw = bw * (it->progress > 1 ? 1 : it->progress); gfx_rrect(X + 16, cy + H - 14 - 6, bw, 6, 3, WHITE_A(61)); if (pw >= 1) gfx_rrect(rtl ? X + 16 + bw - pw : X + 16, cy + H - 14 - 6, pw, 6, 3, col_mix(ACC, 0xffffffffu, 0.2f)); } }
  gfx_scale_pop(); }
/* a card's corner as drawn now (a badge round, handing over to the grown tile's; a 16:9 card's and a poster's at their size) */
static float uf_card_r(const Row *r) { float cw = card_w(r), ch = card_h(r), tile = r->round || WIDE(r) ? UF_TILE(uf_u(r)) : 0;
  return r->round ? cw / 2 + (CARD_R - cw / 2) * tile : WIDE(r) ? CARD_R * (ch / UF_WH + (ch / UF_SH - ch / UF_WH) * tile) : CARD_R * ch / own_h(r); }
/* the art's inner edge melting into the plain panel (fw wide), and the seam's last pixels in the panel's colour (the clip
   rounds to whole pixels); only where there is a panel beside the art (gap: its width now), and the seam line only clear
   of the unit's rounded corners */
static void uf_melt(float ax, float aw, float cy, float uh, float fw, float gap, float R, uint32_t pc, int rtl) { if (gap <= 0.5f) return;
  if (!rtl) { uf_ramp(0, ax + aw - fw, cy, fw, uh, pc, 0, 0, 0); if (gap > R + 2) gfx_rect(ax + aw - 1, cy, 3, uh, pc); } else { uf_ramp(0, ax, cy, fw, uh, pc, 0, 0, 1); if (gap > R + 2) gfx_rect(ax - 2, cy, 3, uh, pc); } }
static void uf_unit(Board *b, Row *r, int ri, int ci, float cy, int active) {
  const Item *it = &r->items.items[ci]; float ux, uw, uh, u = uf_unit_rect(r, ci, &ux, &uw, &uh);
  float pa = sstep(0, UF_HAND(r), u) * uf_edge(r, ci); if (pa <= 0.003f) return; /* (there early: a unit takes its room from its first frame, and is seen to) */ int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, all = !strcmp(it->id, LIVE_ALL_ID), chan = live_type(it->type) || all;
  float s = uh / UF_SH, R = uf_card_r(r) + (24 * s - uf_card_r(r)) * u, aw = UF_AW * s; if (aw > uw) aw = uw; float ax = rtl ? ux + uw - aw : ux; /* (narrower than its art: the art the unit's width, standing in it; right-to-left too, never shifted out past its leading edge) */
  float gap = uw - aw, gr = gap < R ? (gap > 0 ? gap : 0) : R, ex = rtl ? ax - gr : ax, ew = aw + gr, fw = 240 * s * sstep(0, 1, gap / (540 * s)); if (fw > aw * 0.5f) fw = aw * 0.5f; /* (the art drawn a corner wider on the words' side, cut there: no rounded corner at the seam; while the unit is still about as narrow as its art, its far corners are the unit's own, never square ones past the outline. fw: where it melts into the panel, as wide as the panel has room for: no fade across the middle of a poster while a unit opens or folds) */
  gfx_opacity_push(pa); hit_add(ux, cy, uw, uh, card_focus, NULL, ri, ci);
  uint32_t pc = uf_panel(b); gfx_rrect(ux, cy, uw, uh, R, pc); int melt = 1; /* (melt: the plain panel's own gradient over the art's edge) */
  /* the art: the title's backdrop (its poster when it has none); a channel its logo on the panel, its preview in it; All
     channels the channels' wall. One surface with the words' side, one outline (the unit's): nothing in it has an edge of its own */
  if (chan) { int box = !strcmp(hlLast.id, it->id) && hlBxa > 0.003f && ri == b->rowIdx && u > 0.98f;
    /* while the unit takes over from its card (UF_HAND, the card fading under it) what it shows stands exactly where the
       card's does, the card's own tile; only then it spreads over the art (cbw) and the tile hands over to the art's
       logo: never two of one logo or one wall side by side */
    float c0 = card_w(r), k1 = sstep(UF_HAND(r), UF_HAND(r) + 0.3f, u), tt = sstep(UF_HAND(r), UF_HAND(r) + 0.25f, u), cbw = c0 + (aw - c0) * k1; if (cbw > aw) cbw = aw; float cbx = rtl ? ax + aw - cbw : ax;
    gfx_clip_push(ax, cy, aw, uh);
    if (all) livewall_card(rtl ? cbx - gr * k1 : cbx, cy, cbw + gr * k1, uh, R, -1);
    else { gfx_rrect_h(ex, cy, ew, uh, R, rtl ? WHITE_A(0) : WHITE_A(14), rtl ? WHITE_A(14) : WHITE_A(0));
      if (tt < 1) { float tw = UF_SW * RK(r), th = UF_SH * RK(r), ts = uh / th; gfx_opacity_push(1 - tt); gfx_scale_push(ts, ts, cbx + cbw / 2, cy); live_tile(it, cbx + cbw / 2 - tw / 2, cy, tw, th, 3); gfx_scale_pop(); gfx_opacity_pop(); }
      if (tt > 0) { gfx_opacity_push(tt); live_tile(it, cbx, cy, cbw, uh, 2); gfx_opacity_pop(); } }
    gfx_clip_pop(); if (box) { lpk_flush(); hero_live_box(b, R); } }
  else { char bu[512] = "", pu[512]; int landp = uf_land(it, bu, sizeof bu); sb_poster_of(it, pu, sizeof pu); ArtX *A = uf_art(b, ri, ci); int drew, hold; const CardPrep *cp = WIDE(r) ? row_prep(r, ci, 1, &hold, NULL) : NULL; gfx_clip_push(ax, cy, aw, uh);
    if (!(landp && ((!strcmp(A->url, bu) && artx_k(A, UF_ART_T) >= 1) || (!A->url[0] && img_loaded(bu)))) && !A->old[0]) { int under = 0; /* (its picture already in on the unit's first frame: it shows at once, nothing under it is asked for) */ /* its landscape picture not in yet (or it has none): never its poster stretched or cropped into the box. A 16:9 row's card: the picture its card showed (the grown card's, else the compact one's), cover-cropped; a poster's: its poster whole at the leading edge, where its card stood, on its own blur filling the box. The landscape picture then fades in over it */
      if (WIDE(r) && landp) { float asp = 0, k = 0; GLuint t = uf_pic(bu, 640, 360, &asp, &k);
        if (k < 1 && cp && cp->art[0] && img_shaped_loaded(cp->art, (int)UF_WW, (int)UF_WH, CARD_R, 1)) { GLuint st = img_get_shaped(cp->art, (int)UF_WW, (int)UF_WH, CARD_R, 1); if (st) { art_cover(st, UF_WW / UF_WH, ex, cy, ew, uh, R, 0.5f, WHITE_A(255)); under = 1; } } /* (as bright as its card showed it: no dip while the big one comes) */
        if (t && k > 0 && asp > 0) { art_cover(t, asp, ex, cy, ew, uh, R, 0.5f, WHITE_A((int)(255 * k))); under = 1; } }
      if (!under) { uf_blur_fill(pu, !WIDE(r), ex, cy, ew, uh, R, 0.55f, 1); /* (its landscape picture on its way: the blur alone, never the portrait poster sharp in the unit for a few frames before it) */
        if (!landp && img_shaped_loaded(pu, (int)UF_SW, (int)UF_SH, CARD_R, 0)) { GLuint pt = img_get_shaped(pu, (int)UF_SW, (int)UF_SH, CARD_R, 0); float pw = UF_SW * s, px = rtl ? ax + aw - pw : ax; /* a title with a poster alone: its poster whole at the leading edge (the unit's own corners), its trailing edge melting into its blur: no hard line, no corner of its own at the seam */
          if (pt) { gfx_image(pt, px, cy, pw, uh, R, WHITE_A(255), 0, 0, 1, 1);
            float fa2 = 0; GLuint bt = WIDE(r) ? uf_frost(pu, 342, 513, &fa2) : uf_frost(pu, (int)UF_SW, (int)UF_SH, &fa2), mw = 64 * s; int g = (int)(255 * 0.55f);
            if (bt && fa2 > 0.003f && mw < pw) { uint32_t B1 = RGBA(g, g, g + 4, (int)(255 * fa2 + 0.5f)); float sx = rtl ? px : px + pw - mw, u0 = (sx - ex) / ew, u1 = (sx + mw - ex) / ew;
              uf_ramp(bt, sx, cy, mw, uh, B1, u0, u1, rtl); } } } } }
    artxZoom = 0.04f; drew = landp && artx_draw(A, bu, ex, cy, ew, uh, R, 0.5f, 1, UF_ART_T); artxZoom = 0;
    if (!landp) drew = 0;
    float sa = aw >= UF_AW * s * 0.7f && (it->progress > 0 || (cp && cp->left[0])) ? sstep(UF_AW * s * 0.7f, UF_AW * s, aw) : 0; /* (its watching status on the art's foot: there once the art has its width) */
    if (sa > 0.003f) gfx_rrect_v(ex, cy + uh - 150 * s, ew, 150 * s, R, BLACK_A(0), BLACK_A((int)(140 * sa))); /* (a shade at the art's foot only under its watching status, to read it by; never a vignette on every unit) */
    gfx_clip_pop();
    float tk = btr_card_any() > 0.001f && !strcmp(btr_card_title(), it->id) ? btr_card_any() : 0;
    if (tk > 0) { gfx_clip_push(ax, cy, aw, uh); gfx_hole(ex, cy, ew, uh, R, tk); gfx_clip_pop(); } /* a trailer in the poster: in the art, exactly */
    /* the words' side: the frost of the picture shown, the one it is leaving under it while the new one comes */
    ufPwF = UF_UW * RK(r) - aw; { float fa = 0, fo = 0, kx = drew ? artx_k(A, UF_ART_T) : 1; GLuint tn = drew ? uf_frost(A->url, 1280, 720, &fa) : WIDE(r) ? uf_frost(pu, 342, 513, &fa) : uf_frost(pu, (int)UF_SW, (int)UF_SH, &fa), to = drew && kx < 1 && A->old[0] ? uf_frost(A->old, 1280, 720, &fo) : 0;
      if (to && fo >= 1) { uf_frost_draw(to, ax, aw, ux, uw, cy, uh, R, fw, 1, rtl); uf_frost_draw(tn, ax, aw, ux, uw, cy, uh, R, fw, kx * fa, rtl); melt = 0; }
      else { float fp = 0; GLuint tp = drew && fa * kx < 1 ? uf_frost_peek(pu, &fp) : 0; /* its backdrop's glass on its way: the poster's glass it had stays under it, never the plain panel between */
        if ((tn && fa * kx >= 1) || (tp && fp >= 1)) melt = 0; else uf_melt(ax, aw, cy, uh, fw, gap, R, pc, rtl);
        if (tp && fp > 0.003f) uf_frost_draw(tp, ax, aw, ux, uw, cy, uh, R, fw, fp, rtl);
        uf_frost_draw(tn, ax, aw, ux, uw, cy, uh, R, fw, fa * kx, rtl); melt = 0; } }
    /* what its card shows, on the art: playing (the trailer's mark), watched and saved (the cards' discs, on the leading
       corner: the far one melts into the words), how far it has been watched (the cards' line) */
    if (tk > 0 && btr_playing()) playing_mark(ax, cy, uh, tk);
    if (!r->wide) { float mx = 16 * s + (tk > 0 && btr_playing() ? 68 * tk : 0); gfx_scale_push(s, s, rtl ? ax + aw : ax, cy); card_marks(it, rtl ? ax + aw - mx / s - 42 : ax + mx / s, cy + 16, rtl ? -1 : 1); gfx_scale_pop(); }
    if (sa > 0.003f) { float lx = rtl ? ax + aw - 16 * s : ax + 16 * s; /* its watching status, as its card has it, on the art's foot (there once the art has its width, over a trailer too): the time left (or "Next episode", when it airs) in the card's chip, over the line of how far it has been watched. The line as the grown card has it (16 in, its foot 14 up, 6 high), over the clear art only (368 long: it ends where the art starts melting into the words) */
      if (it->progress > 0) { float pw = 368 * s, lh = 6 * s, ly = cy + uh - 20 * s, px = rtl ? lx - pw : lx, qw = pw * (it->progress > 1 ? 1 : it->progress); gfx_opacity_push(sa); gfx_rrect(px, ly, pw, lh, lh / 2, WHITE_A(77)); if (qw >= 1) gfx_rrect(rtl ? px + pw - qw : px, ly, qw, lh, lh / 2, col_mix(ACC, 0xffffffffu, 0.2f)); gfx_opacity_pop(); }
      if (cp && cp->left[0]) { float tw = cp->leftW, th = 10 + text_line_height(22), by = cy + uh / s - (it->progress > 0 ? 20 + 14 : 16) - th, bx = rtl ? lx - tw : lx; /* (drawn at its own size, scaled with the unit about the art's top leading corner) */
        gfx_opacity_push(sa); gfx_scale_push(s, s, lx, cy); gfx_rrect(bx, by, tw, th, 11, RGBA(12, 11, 17, 199)); text_draw(cp->left, bx + 13, by + 5, 22, 700, WHITE_A(255), 0.2f, 0, ALIGN_LEFT); gfx_scale_pop(); gfx_opacity_pop(); } } }
  if (melt) uf_melt(ax, aw, cy, uh, fw, gap, R, pc, rtl); /* (a channel's side into the panel) */
  gfx_rrect_v(ux, cy, uw, uh * 0.5f, R, WHITE_A(10), WHITE_A(0)); /* (a little light from above, over picture and glass alike: one surface, no step at the seam) */
  /* the words: the title's, once the hero has it (they fade in with it), in the panel from x 724 */
  if (b->heroSet && !strcmp(b->view.id, it->id) && u > 0.6f) { HeroView *v = &b->view; HeroLay *hl = hero_lay(b); float ha = b->heroA.v * sstep(0.6f, 1, u) * sstep(1140 * s, 1178 * s, uw), tx = rtl ? ux + uw - 676 * s : ux + 676 * s; /* (the row it is leaving keeps its words while they fade) */
    float in = (1 - b->heroA.v) * (b->heroA.to > 0.5f && app_now() - LS.ufAt < 1.2 ? 1 : 0), /* (only after a move: words that change later, better details arriving, fade in place) */ wx = ri == b->rowIdx ? (rtl ? -1 : 1) * LS.ufDir * 16 * in : 0, wy = ri == b->rowIdx && !LS.ufDir ? 10 * in : 0; /* (coming in: from the side the focus came, or rising a little as the row opens; going out they stay put) */
    if (ha > 0.003f) { gfx_clip_push(ux, cy, uw, uh); gfx_opacity_push(ha); gfx_offset_push(wx, wy); gfx_scale_push(s, s, tx, cy); /* (unscaled from here: the panel's own numbers) */
      float nx = 0; /* (a channel's name on two lines: what is under it that much lower) */
      if (chan) { int px = text_width(v->name, 52, 800, -1.2f) > 470 ? 40 : 52, nl = text_wrap_count(v->name, 470, 2, px, 800, -1.2f); float my = 56 - BL(22) + cy - 8, mw = chan_mark(v, tx, my, 1.0f, 1, uf_panel(b)); /* (LIVE, Checking… or Off air: on one line over the name, never reaching into it) */
        if (!all) { char cb[96]; if (chan_cat(v->id, cb, sizeof cb)[0]) text_draw(cb, rtl ? tx - mw - 18 : tx + mw + 18, my + 18 - text_line_height(22) / 2.0f, 22, 500, WHITE_A(175), 0.3f, 300, al); } /* (where it comes from, beside it, as the Classic hero has it) */ /* its name whole: smaller and on two lines when it is long, never cut at the panel's edge */
        if (nl > 1) { text_draw_wrapped(v->name, tx, cy + 126 - 52 * 1.1f, 470, 2, px, 800, WHITE_A(255), -1.2f, al, px * 1.1f); nx = px * 1.1f * 2 - 52 * 1.1f; } else text_draw(v->name, tx, cy + 126 - px * 1.1f, px, 800, WHITE_A(255), -1.2f, 470, al); }
      else { float kb = 126 - head_h(b, 470, 80, 52) - 12; if (kb > 56) kb = 56; if (b->kickU[0]) text_draw(b->kickU, tx, cy + kb - BL(22), 22, 700, WHITE_A(190), 2.0f, 470, al); head_draw(b, tx, cy + 126, 470, 80, 52, 1, 1); } /* (on 56, higher over a tall logo) */
      facts_draw(b, &hl->mpL, tx, cy + 174 + nx - BL(24), 24, WHITE_A(225), 470, 0);
      if (all) { int tot = 0, nc = live_catalogs(); for (int c = 0; c < nc; c++) { int n = live_catalog(c, NULL, NULL); if (n > 0) tot += n; } /* All channels: what it is and what is in it, where a title's description stands */
        int dn = text_wrap_count(T("All your live add-ons, in one place."), 470, 2, 22, 400, 0); text_draw_wrapped(T("All your live add-ons, in one place."), tx, cy + 194 - 4, 470, 2, 22, 400, WHITE_A(205), 0, al, 28);
        if (tot > 0) { char nb[16], cb[16], line[160]; snprintf(nb, sizeof nb, "%d", tot); snprintf(cb, sizeof cb, "%d", nc); snprintf(line, sizeof line, "%s  \xc2\xb7  %s", T1("{n} channels", "n", nb), nc == 1 ? T("1 catalog") : T1("{n} catalogs", "n", cb)); text_draw(line, tx, cy + 194 - 4 + (dn > 0 ? dn : 1) * 28 + 12, 22, 500, WHITE_A(160), 0, 470, al); } }
      int pl = play_pill(b);
      float pTop = 360 - 20 - play_h(24); int mxl = pl ? (int)((pTop - 16 - 190) / 28) : 4; if (mxl > 4) mxl = 4; if (mxl < 1) mxl = 1;
      if (!chan && v->desc[0]) { int dn; const char *dd = desc_fit(v->desc, 470, mxl, 22, &dn); text_draw_wrapped(dd, tx, cy + 194 - 4, 470, dn, 22, 400, WHITE_A(205), 0, al, 28); } /* (never cut mid-text: desc_fit) */
      if (pl) play_line(b, &b->viewIt, tx, cy + pTop, 24, 1, al); /* (at the glass's foot) */
      else if (b->vLeft[0] && !chan && !r->wide) text_draw(b->vLeft, tx, cy + 336 - BL(22), 22, 600, WHITE_A(200), 0, 470, al);
      gfx_scale_pop(); gfx_offset_pop(); gfx_opacity_pop(); gfx_clip_pop(); } }
  if (active) { if (ED.rest.v > 0.003f) st_rest_ring(ux, cy, uw, uh, R, 1); else gfx_ring_out(ux - 4, cy - 4, uw + 8, uh + 8, R + 4, 5, WHITE_A(255)); float hp = app_hold_progress(); if (hp > 0) hold_trace_draw(ux, cy, uw, uh, R, ease_apply(EASE_IN_OUT, hp)); }
  else if (b->kind == 0 && ED.on && ri == b->rowIdx && ci == r->col) st_rest_ring(ux, cy, uw, uh, R, 1); /* (the studio open: resting) */
  gfx_opacity_pop(); }
static void uf_row_draw(Board *b, Row *r, int ri, float y, int near, float rowA) {
  int rtl = app_rtl(), active = focusOn(b) && ri == b->rowIdx, edit = ovNoTitle; float u = clampf(r->uk.v, 0, 1);
  float d = 0.04f + (ri < 3 ? ri : 3) * 0.06f, rx = app_revealing() ? 30 * (1 - ease_apply(EASE_WEB, app_reveal_x(d, 0.5f))) : 0, ra = ease_apply(EASE_CSS_EASE, app_reveal_x(d, 0.4f)) * rowA;
  if (ra <= 0.001f) return; if (!r->locAt && r->items.n && near) r->locAt = app_now();
  gfx_offset_push(nudge_x(&r->nudge), nudge_y(&r->nudge) + rx); gfx_opacity_push(ra);
  if (!edit) { float k = RK(r), bl = y + BL(tpx_f(r)), tx = rtl ? SB_W - 48 : 48; int t0 = (int)(26 * k + 0.5f), t1 = (int)(30 * k + 0.5f); if (t0 < 22) t0 = 22; if (t1 < 22) t1 = 22; uint32_t tc = WHITE_A((int)(153 + 102 * u));
    if (t0 == t1 || u <= 0.001f || u >= 0.999f) { int tp = u < 0.5f ? t0 : t1; text_draw(T(r->title), tx, bl - BL(tp), tp, 700, tc, -0.3f, SB_W - 260, rtl ? ALIGN_RIGHT : ALIGN_LEFT); }
    else { float sc = (t0 + (t1 - t0) * u) / t1; gfx_scale_push(sc, sc, tx, bl); text_draw(T(r->title), tx, bl - BL(t1), t1, 700, tc, -0.3f, SB_W - 260, rtl ? ALIGN_RIGHT : ALIGN_LEFT); gfx_scale_pop(); } /* (growing: its open size's one picture scaled on its baseline, never a second size made half way: no jump, no frame without it) */
    if (u > 0.01f && b->kind == 0 && !editing(b)) { int n = 0, at = 0; for (int i = 0; i < b->n; i++) if (row_on(b, i)) { n++; if (i == ri) at = n; } char nb[24]; snprintf(nb, sizeof nb, "%d / %d", at, n);
      text_draw(nb, rtl ? 48 : SB_W - 48, y + BL(tpx_f(r)) - BL(24), 24, 500, WHITE_A((int)(128 * u)), 0, 0, rtl ? ALIGN_LEFT : ALIGN_RIGHT); } }
  float cy = y + cards_dy(r), cw = card_w(r), ch = card_h(r), stepC = step_of(r), offc = r->off.v / stepC, tile = r->round || WIDE(r) ? UF_TILE(u) : 0;
  prep_check(r); lift_fade(1);
  int i0 = (int)floorf(offc) - 1, i1 = (int)offc + (int)(SB_W / uf_step(r)) + 1; if (i0 < 0) i0 = 0; if (i1 > r->items.n - 1) i1 = r->items.n - 1;
  for (int i = i0; i <= i1; i++) { float x = uf_x(r, i); if (x > SB_W || x + cw < 0 || (u > 0 && uf_e(r, i) >= UF_HAND(r))) continue; /* (a card whose unit is fully there over it: not drawn; until then it stays whole under its unit coming in, so nothing dips) */
    float X = rtl ? SB_W - x - cw : x, ea = uf_edge(r, i); if (ea <= 0.003f) continue; hit_add(X, cy, cw, ch, card_focus, NULL, ri, i);
    int hold; const CardPrep *cp = row_prep(r, i, near, &hold, NULL);
    if (ea < 1) gfx_opacity_push(ea);
    if (!r->round && !WIDE(r)) card_at(r, &r->items.items[i], cp, X, cy, cw, ch, !hold && near, 0, 0);
    else if (WIDE(r)) { if (tile < 1) { float kw = UF_WW * ch / UF_WH; if (tile > 0) { gfx_opacity_push(1 - tile); gfx_clip_push(X, cy, cw, ch); } card_at(r, &r->items.items[i], cp, X + (cw - kw) / 2, cy, kw, ch, !hold && near, 0, 0); if (tile > 0) { gfx_clip_pop(); gfx_opacity_pop(); } } /* (a 16:9 row: the compact card, whole and in proportion (growing, cut to the card's box as that narrows), handing over half way to the grown card: uf_wide_card) */
      if (tile > 0) { gfx_opacity_push(tile); uf_wide_card(&r->items.items[i], cp, X, cy, cw, ch); gfx_opacity_pop(); } }
    else { if (tile < 1) { if (tile > 0) gfx_opacity_push(1 - tile); ufNameK = 1 - sstep(0, 0.3f, u); card_at(r, &r->items.items[i], cp, X, cy, cw, cw, !hold && near, 0, 0); ufNameK = 1; if (tile > 0) gfx_opacity_pop(); } /* (a live row: the badge, its side the card's width; handing over to the tile as the row grows) */
      if (tile > 0) { const Item *ti = &r->items.items[i]; float tw = UF_SW * RK(r), th = UF_SH * RK(r), ts = ch / th, rr = cw / 2 + (CARD_R - cw / 2) * tile; gfx_opacity_push(tile);
        if (!strcmp(ti->id, LIVE_ALL_ID)) livewall_card(X, cy, cw, ch, rr, -1); /* (no edge of its own: the focus ring is the one outline) */
        else { gfx_rrect(X, cy, cw, ch, rr, RGB(0x1c, 0x1f, 0x28)); gfx_rrect_v(X, cy, cw, ch * 0.6f, rr, WHITE_A(10), WHITE_A(0)); gfx_scale_push(ts, ts, X + cw / 2, cy); live_tile(ti, X + cw / 2 - tw / 2, cy, tw, th, 3); gfx_scale_pop(); }
        gfx_opacity_pop(); } } /* (the tile's box at the card's size with the outline's own corner; its logo and name made at the tile's full size, scaled evenly: never squeezed while the row grows, one picture of each whatever the growth) */
    if (ea < 1) gfx_opacity_pop();
    if (active && i == r->col && ED.rest.v <= 0.003f) { float pa = sstep(0, UF_HAND(r), uf_e(r, i)); /* the focused card before its unit is there (the first frames of a move, a held key running along the row): the outline on the card itself, handing over to the unit's as it comes */
      if (pa < 1) gfx_ring_out(X - 4, cy - 4, cw + 8, ch + 8, uf_card_r(r) + 4, 5, WHITE_A((int)(255 * (1 - pa)))); } }
  if (near) { row_prefetch(r, 0, i1 + 1, i1 + 6); row_prefetch(r, 1, i0 - 2, i0 - 1); }
  if (u > 0.001f) { int a = (int)floorf(r->fc.v); /* the unit: the focused card's, and while it goes from one to the next the one closing (drawn first, the focused one's outline over all) */
    for (int q = a; q <= a + 1; q++) if (q >= 0 && q < r->items.n && q != r->col && uf_e(r, q) > 0.001f) uf_unit(b, r, ri, q, cy, 0);
    if (r->col < r->items.n && uf_e(r, r->col) > 0.001f) uf_unit(b, r, ri, r->col, cy, active); }
  gfx_opacity_pop(); gfx_offset_pop(); }
/* Home: row i starts on the screen below the focused row vi (a smaller Home shows more rows, never a gap under them) */
static int fits_below(Board *b, int vi, int i) { float y = rows_top(b); for (int q = vi; q < i && q < b->n; q++) if (!b->rows[q].hidden && !b->rows[q].shelved) y += row_h(&b->rows[q]); return y < SB_H - 40; }
static void board_page(Board *b) {
  int ly = b->kind == 0 ? style_shown() : 0; if (ly) lay_backdrop(b); /* (the layouts' veils or their flat page's glow, under the words) */
  hero_draw(b);
  { float vk = btr_card_any(); if (vk > 0.001f) { int va = (int)(150 * vk); /* a trailer in a poster: the screen's edges darken around it (a vignette), as a cinema dims */
      gfx_rrect_v(0, 0, SB_W, 340, 0, BLACK_A(va), BLACK_A(0)); gfx_rrect_v(0, SB_H - 300, SB_W, 300, 0, BLACK_A(0), BLACK_A(va));
      gfx_rrect_h(0, 0, 460, SB_H, 0, BLACK_A(va), BLACK_A(0)); gfx_rrect_h(SB_W - 460, 0, 460, SB_H, 0, BLACK_A(0), BLACK_A(va)); } }
  if (ly) { lay_rows_draw(b); return; } /* (their own pages) */
  int disc = b->kind == 1; float sy = disc ? b->spotY.v : 0, ra0 = disc ? b->rowsA.v : 1, clipTop = disc ? ROWS_TOP + sy + FILT_H - 8 : rows_top(b), hk = b->kind == 0 ? hs_k() : 1; /* (Discover: the grid scrolls under its strip, which stays put; hk: Home dipping out while its layout changes) */
  gfx_clip_push(0, clipTop, SB_W, SB_H - clipTop);
  gfx_offset_push(0, b->hostY.v + sy);
  float y = rows_top(b);
  int vis = 0, filtI = -1; float filtY = 0;
  for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; if (r->hidden || r->shelved) continue; float h = row_h(r);
    if (disc && r->filt) { filtI = i; filtY = y; y += h; continue; } /* (drawn after, where it stays) */
    /* a tab switch: each row in view rises 28 px and fades in, 50 ms after the one above (0.32 s each, the glide's curve) */
    float rk = 1, rdy = 0; if (b->fade.on) { float t = (timer_x(&b->fade) * 0.5f - 0.05f * (vis < 4 ? vis : 4)) / 0.38f; rk = ease_apply(EASE_CSS_EASEOUT, t < 0 ? 0 : t > 1 ? 1 : t); rdy = 28 * (1 - rk); }
    int inView = r->a.v > 0.001f && y + b->hostY.v + sy < SB_H && y + h + b->hostY.v + sy > clipTop;
    if (inView) { vis++; if (rdy > 0.01f) gfx_offset_push(0, rdy); row_draw(b, r, i, y, abs(i - b->rowIdx) <= 3, (r->filt ? 1 : ra0) * rk * r->a.v * hk); if (rdy > 0.01f) gfx_offset_pop(); }
    else if (abs(i - b->rowIdx) <= 2) { int c0 = (int)(r->off.v / step_of(r)); row_prefetch(r, 2, c0 - 1, c0 + 7); } /* off screen but one or two presses away */
    y += h; }
  gfx_offset_pop();
  gfx_clip_pop();
  if (filtI >= 0) { Row *r = &b->rows[filtI]; float rk = 1; /* (the strip never replays: a choice applied keeps it as it is) */
    float sm = 1 - 0.81f * btr_melt(); /* a background trailer: the strip melts with the rows */
    gfx_offset_push(0, sy); row_draw(b, r, filtI, filtY, 1, rk * r->a.v * sm); if (sm < 1) gfx_opacity_push(sm); filt_list_draw(b); if (sm < 1) gfx_opacity_pop(); gfx_offset_pop(); } /* the strip and its list over everything: never cut */
}
/* Home: its page (Arrange rows: zoomed out to its list; a new layout rising 24 px into place as it fades in), then the studio over it */
static void board_draw(void) {
  Board *b = cur(); if (!b) return;
  float kk = b->kind == 0 ? ease_apply(EASE_CSS_EASE, ED.ak.v) : 0; /* Arrange rows: Home steps back and darkens, the list comes in over it */
  if (kk < 0.999f) { float rise = b->kind == 0 && hsShown >= 0 && hsShown == home_style() && hsA.to > 0.5f ? 24 * (1 - hsA.v) : 0, z = 1 - 0.05f * kk;
    if (kk > 0.001f) { gfx_opacity_push(1 - kk); gfx_scale_push(z, z, SB_W / 2, SB_H / 2); }
    if (rise > 0.01f) gfx_offset_push(0, rise); board_page(b); if (rise > 0.01f) gfx_offset_pop();
    if (kk > 0.001f) { gfx_scale_pop(); gfx_opacity_pop(); } }
  if (kk > 0.001f) { int ly = style_shown(); if (ly) { gfx_opacity_push(kk); lay_backdrop(b); gfx_opacity_pop(); } /* (the layouts' own page and its colour stay under it) */
    gfx_rect(0, 0, SB_W, SB_H, BLACK_A((int)(170 * kk))); ov_draw(b, kk); }
  if (b->kind == 0) studio_draw(b);
}
/* the first cards of the first rows (as drawn): asked for; whether all are in */
static int first_cards(Board *b, int nrows) {
  int seen = 0, want = 0, got = 0; if (!b->n) return 0;
  for (int r = 0; r < b->n && seen < nrows; r++) { Row *row = &b->rows[r]; if (row->hidden || !row->items.n) continue; seen++;
    prep_check(row);
    for (int c = 0; c < 6 && c < row->items.n; c++) { want++; int hold; const CardPrep *cp = row_prep(row, c, 0, &hold, NULL); const char *src = cp ? cp->pre : "";
      if (!*src) { got++; continue; } int cw = (int)own_w(row), ch = (int)own_h(row), fit = land(row) ? 1 : 0; /* the same shaped picture the card draws (at its own size: Home's size scales it whole) */
      img_get_shaped(src, cw, ch, CARD_R, fit); if (img_shaped_loaded(src, cw, ch, CARD_R, fit) || img_shaped_failed(src, cw, ch, CARD_R, fit)) got++; } }
  return seen && got >= want;
}
int board_home_ready(void) {
  Board *b = &boards[0]; if (!first_cards(b, 2)) return 0;
  if (!b->heroSet || !b->heroShown) return 0;
  return bg_current()[0] && img_loaded(bg_current());
}
/* a tab not on screen made ready in the background: its rows (and Discover's spotlight) asked for, then what its
   first screen shows: the first title's details, translation, logo and backdrop, the first cards. 1 when all is in */
static int board_warm(Board *b) {
  if (cur() == b) return 1;
  if (!b->built) { b->built = 1; b->libVer = lib_version(); b->adSig = sb_addons_sig(); load_catalog_rows(b, b->kind == 1, 0); if (b->kind == 1) feat_fill(b); return 0; }
  if (b->kind == 0) lay_shapes(b); /* (its rows' shapes before its first cards are asked for) */
  const Item *it = focused_of(b); if (!it) return 0;
  if (b->kind == 1 && spotOn(b) && !b->nfeat) return 0; /* the spotlight's titles first */
  int sp = spotOn(b), row = sp ? FEAT_ROW : b->rowIdx, col = sp ? b->featIdx % b->nfeat : b->rows[b->rowIdx].col;
  if (!sb_meta_cached(it->type, it->id)) meta_ask(b, row, col);
  int loc = !tmdb_wanted(it->id) || tmdb_loc(it->type, it->id, 1) != NULL; /* (asks for it) */
  char u[512]; int pics = 1, cards = 1;
  /* pictures only where memory allows: on a small budget another tab's pictures would push out the ones on screen
     (they loaded again in view) */
  if (img_budget_mb() >= 80) {
    logo_src(it, u, sizeof u); if (u[0]) { img_prefetch_pri(u, 520, 175); pics = pics && (img_loaded(u) || img_failed(u)); }
    if (sb_bg_mid(it, u, sizeof u)[0]) { img_get(u, 1280, 720, NULL); pics = pics && (img_loaded(u) || img_failed(u)); } /* at the size the backdrop draws it */
    cards = first_cards(b, b->kind == 1 ? 1 : 2); }
  return loc && pics && cards && sb_meta_cached(it->type, it->id) != NULL;
}
/* right after start: Discover, Home and the Library get their first screen ready one after the other, a little
   at a time (every quarter second, never while the remote moves), so a tab switch never shows a first load; each
   gets 10 s at most */
void tabs_warm_tick(void) {
  static double t0, next, tabAt; static int step;
  if (step >= 3 || !app_splash_done || SCR == SCR_LOGIN || player_open()) return;
  double now = app_now(); if (!t0) { t0 = now + 1.5; return; } /* the first screen settles first */
  if (now < t0 || now < next || app_idle() < 0.6f) return; next = now + 0.25;
  if (!tabAt) tabAt = now;
  int done = step == 0 ? board_warm(&boards[1]) : step == 1 ? board_warm(&boards[0]) : lib_warm();
  if (done || now - tabAt > 10) { static const char *const nm[3] = { "Discover", "Home", "Library" }; fprintf(stderr, "[warm] %s %s in %.1f s\n", nm[step], done ? "ready" : "gave up", now - tabAt); step++; tabAt = 0; }
}
void board_invalidate(void) { boards[0].built = 0; }
/* Home's rows of one source asked again where they are (their items stay until the answer replaces them): Trakt's
   watchlist changed elsewhere. A Home not made yet asks them anyway when it is */
void board_reask_url_prefix(const char *pfx) { Board *b = &boards[0]; if (!b->built) return; size_t n = strlen(pfx);
  for (int i = 0; i < b->n; i++) { Row *r = &b->rows[i]; if (r->hasDef && !r->closing && !strncmp(r->def.url, pfx, n)) sb_catalog(&r->def, on_catalog, tok(b, i)); } }
void board_addons_changed(void) { boards[0].built = 0; boards[1].built = 0; boards[1].nfeat = 0; } /* (an addon on or off, or another profile's: Home and Discover made again, their catalogs as they are now) */
/* the bar hands the focus down: the first row (Discover: its spotlight) */
void board_from_bar(void) { Board *b = cur(); if (!b) return; int n = first_visible_row(b, 0, 1); b->rowIdx = n >= 0 ? n : 0;
  if (b->kind == 1) { b->featOn = 1; feat_arm(b); } hero_soon(b, hs_ms(b)); }
/* the titles of the moment for the screensaver: the spotlight, then the first rows of Home and Discover (6 of each) */
int board_saver_items(Item *out, int max) {
  int n = 0; Board *d = &boards[1];
  #define TAKE(it) do { const Item *x_ = (it); char bu_[512]; int dup_ = 0; if (!x_->id[0] || n >= max) break; for (int q_ = 0; q_ < n; q_++) if (!strcmp(out[q_].id, x_->id)) dup_ = 1; if (!dup_ && sb_bg_mid(x_, bu_, sizeof bu_)[0]) out[n++] = *x_; } while (0)
  for (int j = 0; j < d->nfeat && j < 6; j++) TAKE(&d->feat[j]);
  for (int bi = 0; bi < 2; bi++) { Board *b = &boards[bi]; for (int r = 0; r < b->n && r < 4; r++) for (int j = 0; j < b->rows[r].items.n && j < 6; j++) TAKE(&b->rows[r].items.items[j]); }
  #undef TAKE
  return n;
}
/* a trailer in the poster (Settings › Trailers on Home): the focused poster grows into a 16:9 card as tall as it, to the
   reading side; near the edge it grows back the other way, and the cards before it make way */
static int tr_can(const Row *r) { return r && !r->round && !r->grid && !r->filt && !r->closing; } /* (a wide card, Continue Watching or Upcoming: already 16:9, it plays in it as it is) */
int board_trailer_rect(float *x, float *y, float *w, float *h) {
  Board *b = cur(); if (b && b->kind == 1 && fy_car(b) && spotOn(b)) return fy_trailer_rect(b, x, y, w, h); /* (the For you shelf: its unfolded poster) */
  if (!b || spotOn(b) || b->rowIdx >= b->n || topNav.active || editing(b) || (b->kind == 0 && ED.on && !homeedit_trailer_item(NULL))) return 0; Row *r = &b->rows[b->rowIdx]; if (!tr_can(r) || r->col >= r->items.n) return 0; /* (the studio: only its trailer preview) */
  int ly = b->kind == 0 ? style_shown() : 0;
  if (ly == LY_UNFOLD) return uf_art_rect(b, x, y, w, h); /* (Unfold: the unit's art, exactly; nothing grows) */
  if (ly) { if (ly == LY_CINEMA && b->rowIdx != LS.ciRow) return 0; float top = lay_row_top(b, b->rowIdx) + cards_dy(r), cw = card_w(r), cx = row_x0(r) + r->col * step_of(r) - r->off.v, dl, dr; if (app_rtl()) cx = SB_W - cx - cw;
    tr_full(r, cx, top, x, y, w, h, &dl, &dr); return 1; } /* (Cinema: its 16:9 card plays as it is) */
  float cy = rows_top(b) + b->hostY.v; for (int i = 0; i < b->rowIdx; i++) if (!b->rows[i].hidden) cy += row_h(&b->rows[i]);
  float cw = card_w(r), ch = card_h(r), cx = row_x0(r) + r->col * step_of(r) - r->off.v; if (app_rtl()) cx = SB_W - cx - cw;
  float top = cy + (18 * GK(r) + text_line_height(title_px(r)) + 26 * GK(r)), dl, dr; (void)ch;
  tr_full(r, cx, top, x, y, w, h, &dl, &dr); if (b->kind == 1) *y += b->spotY.v; return 1; }
/* the backdrop's face: Unfold has none, its flat page instead (it glides in and out, 0.32 s, as Home in that layout comes
   and goes: a title page, another tab, the full backdrop again) */
void board_bg_face(BgFace *f) {
  static Tween dk; static double at; static int init; double now = app_now(); float dt = at > 0 ? (float)(now - at) : 0; if (dt > 0.1f) dt = 0.1f;
  int st = style_shown(); float wd = SCR == SCR_HOME && st == LY_UNFOLD ? 1.f : 0.f;
  if (!init) { init = 1; tween_set(&dk, wd); } if (now != at) { at = now; tween_to(&dk, wd, 0.32f, EASE_CSS_EASE); tween_tick(&dk, dt); } /* (asked twice in a frame: ticked once) */
  uint32_t fl = dk.v > 0.002f ? col_mix(LAY_FLAT, lay_theme(&boards[0]), 0.09f) : LAY_FLAT; /* (the flat page itself a shade of the theme) */
  f->fade = 1 - dk.v; f->flat = (fl & 0x00ffffffu) | ((uint32_t)(dk.v * 255 + .5f) << 24); }
/* no background trailer behind Unfold (no backdrop) */
int board_bg_hidden(void) { return SCR == SCR_HOME && style_shown() == LY_UNFOLD; }
/* where the focused card is (a title page grows out of it) */
static int board_origin(float *x, float *y) {
  Board *b = cur(); if (!b || spotOn(b) || b->rowIdx >= b->n || topNav.active) return 0; Row *r = &b->rows[b->rowIdx]; if (r->col >= r->items.n) return 0;
  if (b->kind == 0 && style_shown()) { float top = lay_row_top(b, b->rowIdx) + cards_dy(r), cw = card_w(r), ch = card_h(r), cx = row_x0(r) + r->col * step_of(r) - r->off.v; if (app_rtl()) cx = SB_W - cx - cw;
    if (style_shown() == LY_UNFOLD) { float ux, uw, uh; uf_unit_rect(r, r->col, &ux, &uw, &uh); *x = ux + uw / 2; *y = top + uh / 2; return 1; }
    *x = cx + cw / 2; *y = top + ch / 2; return 1; }
  float cy = rows_top(b) + b->hostY.v; for (int i = 0; i < b->rowIdx; i++) if (!b->rows[i].hidden) cy += row_h(&b->rows[i]);
  float cw = card_w(r), ch = card_h(r), cx = row_x0(r) + r->col * step_of(r) - r->off.v; if (app_rtl()) cx = SB_W - cx - cw;
  *x = cx + cw / 2; *y = cy + (r->grid ? 18 : 18 * GK(r) + text_line_height(title_px(r)) + 26 * GK(r)) + ch / 2; if (b->kind == 1) *y += b->spotY.v; return 1;
}
/* the library or the addon list changed under the board on screen: its rows reload where they stand, the
   highlight stays on the same row (found by its title: Continue Watching comes and goes) and card, and no
   entrance is replayed */
void board_rebuild(void) { /* (a sync or a change of the library or the addons) the rows found again by what they are, the focus on the very title, what they had loaded kept, the cards gliding to new places */
  Board *b = cur(); if (!b) return;
  if (b->kind == 1) { b->libVer = lib_version(); hero_soon(b, 70); return; } /* (Discover keeps its listing where it is) */
  b->built = 1; b->libVer = lib_version(); b->adSig = sb_addons_sig(); keepItems = 1; load_catalog_rows(b, b->kind == 1, b->n > 0); keepItems = 0;
  hero_soon(b, 70);
}
void board_refresh_current(void) { Board *b = cur(); if (b) { b->built = 0; board_enter_k(b); } }
/* the library changed under the page (watched, added, removed): its rows take the change in place, nothing replays (the
   card that changed says so itself) */
void board_refresh_quiet(void) { Board *b = cur(); if (!b) return; if (b->kind == 1) { b->libVer = lib_version(); if (b->adSig != sb_addons_sig()) { b->nfeat = 0; b->built = 1; b->adSig = sb_addons_sig(); load_catalog_rows(b, 1, 0); feat_fill(b); fy_enter(b); } return; } /* (on screen when the addons changed, another profile's from a phone: its catalogs asked again) */ /* Discover: its catalog does not change with the library (each poster shows its own saved / watched badge); nothing is asked again, nothing moves */
  b->built = 1; b->libVer = lib_version(); b->adSig = sb_addons_sig(); keepItems = 1; load_catalog_rows(b, b->kind == 1, b->n > 0); keepItems = 0; } /* (a library change: the catalogs' rows keep what they had) */
/* the row the focus is on, when it lists id (a channel's line-up: Up / Down in the player goes along it) */
int board_row_items(const char *id, const Item **items) {
  Board *b = cur(); if (!b || b->rowIdx < 0 || b->rowIdx >= b->n) return 0; const Row *r = &b->rows[b->rowIdx];
  for (int i = 0; i < r->items.n; i++) if (!strcmp(r->items.items[i].id, id)) { *items = r->items.items; return r->items.n; } return 0;
}
Screen homeScreen = { enter_home, leave_home, key_home, board_tick, board_draw, focused_cur, NULL, NULL, board_origin };
Screen discScreen = { enter_disc, NULL, key_disc, board_tick, board_draw, focused_cur, NULL, NULL, board_origin };
__attribute__((constructor)) static void board_kinds(void) { boards[0].kind = 0; boards[1].kind = 1; boards[1].featOn = 1; tween_set(&boards[1].rowsA, 1); for (int i = 0; i < 2; i++) tween_set(&boards[i].logoIn, 1); } /* Discover opens on its spotlight */
int board_sample(Item *out, int max, char *rowTitle, int cap) {
  int n = 0; if (cap > 0) rowTitle[0] = 0;
  for (int k = 0; k < 2 && !n; k++) { Board *b = &boards[k];
    for (int i = 0; i < b->n && n < max; i++) { const Row *r = &b->rows[i]; if (r->wide || r->hidden) continue;
      int got = 0; for (int j = 0; j < r->items.n && n < max; j++) { const Item *it = &r->items.items[j]; if (!it->poster[0] || (strcmp(it->type, "movie") && strcmp(it->type, "series"))) continue; out[n++] = *it; got = 1; } /* (films and shows with their posters: never a channel) */
      if (got && cap > 0 && !rowTitle[0]) snprintf(rowTitle, (size_t)cap, "%s", T(r->title)); } }
  return n;
}
void board_home_relayout(void) { Board *b = &boards[0]; if (!b->built) return; keepItems = 1; load_catalog_rows(b, 0, b->n > 0); keepItems = 0; }
void board_home_rescale(void) { } /* (the size glides there by itself: home_size_tick) */
static void home_size_tick(float dt) { Board *b = &boards[0]; float t = home_k();
  { int st = home_style(); if (hsShown < 0) { tween_set(&hsA, 1); hsShown = st; }
    if (hsShown != st) { if (hsA.to != 0) tween_to(&hsA, 0, 0.12f, EASE_CSS_EASEIN); if (hsA.v <= 0.01f) { hsShown = st; LS.snap = 1; LS.ciRow = LS.ufRow = -1; for (int i = 0; i < b->n; i++) { b->rows[i].ukSet = 0; slide_row(&b->rows[i]); tween_set(&b->rows[i].off, b->rows[i].off.to); } } } /* (out of sight: the new layout's places at once) */
    else if (hsA.to != 1) tween_to(&hsA, 1, 0.2f, EASE_SNAP); tween_tick(&hsA, dt); } /* (out 0.12 s, the new one in 0.2 s rising 24 px: board_draw) */
  if (hkA.v <= 0) tween_set(&hkA, t); else if (hkA.to != t) tween_to(&hkA, t, 0.35f, EASE_CSS_EASE);
  if (!hkA.on) return; tween_tick(&hkA, dt); for (int i = 0; i < b->n; i++) { b->rows[i].k = home_cardk(hkA.v); slide_row(&b->rows[i]); tween_set(&b->rows[i].off, b->rows[i].off.to); } }
/* ---- the Appearance studio ----
   Every Appearance setting changed on the real Home and seen there at once: a slim glass rail on the trailing edge (96
   wide, a stop per category) and one glass card beside it, as tall as its choices. Two levels: the rail (Up / Down a
   category, the card following; OK or toward Home into the card) and the card (focus previews, OK keeps, a tick on the
   kept one; Back, or toward the edge from its last column, back to the rail with the kept value put back). A preview
   goes through store_preview: Home, the top bar's glass and clock and the trailer read the setting as they always do,
   so what is seen is what will be kept. The layouts are never drawn here (no thumbnail of their own to drift from
   them): the Layout card holds their names, and the real Home re-flows into the one focused 180 ms after the focus
   rests. Rows opens Arrange rows, on the real Home too: the rows themselves are picked up, carried and hidden where they
   stand (its note: arr_enter). Saved under Settings › Appearance's own keys (they follow the person: store.c, profiles.c). */
#include "screens/settings.h"
#include "ui/spoil.h"
#include "core/trailer.h"
#include "core/bgtrailer.h"
#include "core/json.h"
extern const uint32_t *settings_accent_rgb(int i); /* (core/app.c: the accent's colours) */
static const char *const CAT_NAME[NCATS] = { "Layout", "Colour", "Trailers", "Rows", "Spoilers", "Clock", "Screensaver", "Apply" };
static const char *const CAT_ICON[NCATS] = { "st_layout", "st_colour", "st_trailer", "st_rows", "st_spoil", "st_clock", "st_saver", "check" };
static const char *const CAT_KEY[NCATS] = { "homeStyle", "accent", "trailerPlace", NULL, "spoilers", "clockFormat", "ssDelay", NULL };
#define NLAY 3
static const char *const LAY_NAME[NLAY] = { "Classic", "Cinema", "Unfold" }; /* (LY_CLASSIC, LY_CINEMA, LY_UNFOLD) */
static const char *const LAY_VAL[NLAY] = { "0", "1", "3" }; /* (homeStyle's numbers: 2 was Billboard's) */
static int lastCat = C_LAYOUT; /* yellow opens on the category used last (Layout the first time: yellow was Edit Home) */
#define ST_RX 1776.0f  /* the rail (left to right; right to left it is mirrored): 96 wide, its stops 92 apart round y 576 */
#define ST_RW 96.0f
#define ST_CX 1316.0f  /* the card: 440 wide, 20 from the rail, its words 30 inside (380 wide) */
#define ST_CW 440.0f
#define ST_IN 30.0f
#define ST_TOP 138.0f  /* Arrange rows: the strips from y 138, 130 apart, 1200 x 112 from x 360 */
#define ST_PITCH 130.0f
#define ARR_NAME_W 380.0f /* a strip's name: from x 444 to just before its cards (x 840) */
static float MXR(float x, float w) { return app_rtl() ? SB_W - x - w : x; }
static int st_cats(int *out) { if (home_rows_only()) { out[0] = C_ROWS; out[1] = C_APPLY; return 2; } for (int i = 0; i < NCATS; i++) out[i] = i; return NCATS; }
static int st_stop(int cat) { int c[NCATS], n = st_cats(c); for (int i = 0; i < n; i++) if (c[i] == cat) return i; return 0; }
static float st_rail_h(void) { int c[NCATS], n = st_cats(c); return 92.0f * (float)(n - 1) + 96; }
static float st_stop_y(float i) { return 576 - st_rail_h() / 2 + 48 + 92 * i; }
static float st_card_y(int cat, float h) { float y = st_stop_y((float)st_stop(cat)) - h / 2; if (y > 1040 - h) y = 1040 - h; if (y < 110) y = 110; return y; }
static const char *st_def(int cat) { return cat == C_LAYOUT ? "0" : settings_look_default(CAT_KEY[cat]); }
static const char *st_kept(int cat) { if (!CAT_KEY[cat]) return ""; const char *v = store_kept(CAT_KEY[cat], st_def(cat));
  if (cat == C_LAYOUT && strcmp(v, "1") && strcmp(v, "3")) return "0"; return v; } /* (a layout kept as Billboard's 2, or unknown: Classic, as Home shows it) */
/* the card's choices, as laid out (x across its 380, y from its top). Every label is measured in the language shown: a
   row whose words don't fit beside its control takes two lines (94 tall), a stepper whose word is longer than the room
   beside its control puts the control under it (100 tall), and the card grows with them; nothing is ever cut or ends in
   an ellipsis (studio_fit_check measures every language against these same boxes) */
enum { IK_OPT, IK_SW, IK_SWITCH, IK_TILE, IK_STEP, IK_ACT };
enum { A_ARRANGE, A_RESET, A_SAVER, A_DORESET, A_CANCEL };
typedef struct { int kind, act, off, ci, nl, stack; float x, y, w, h, room; const char *lb, *val; } SItem;
/* a card's whole layout: its choices and where its other parts stand (the title's lines; the reset's or Apply's words; the
   colour sources; Trailers' "Where", its tiles' words and the no-trailer line; the spoiler sample; the colour's name) */
typedef struct { int cat, confirm, n, tl, bl, wl, tln, ntl; float h, bodyY, srcY, whereY, ntY, sampleY, nameY; SItem it[32]; } SLay;
static SLay SL, SLo; /* the card shown, and the one it is crossfading from (a move along the rail) */
#define RESET_BODY "Layout, size, rows, colour, clock, spoilers, screensaver and trailers go back to how they started."
#define APPLY_BODY "Keep everything as it is now and go back to Home."
#define ST_W 380.0f
#define ROW_LH 30.0f
static float st_vol_w(void) { return text_width("100", 26, 700, 0) + 12 + 10 * 13 - 4; } /* Volume: its value and ten small steps */
static float st_ctrl_w(const SItem *t) { /* the room the row's far end takes (its control, and the gap before it) */
  if (t->kind == IK_OPT) return 28 + 16; if (t->kind == IK_SWITCH) return 72 + 16;
  if (t->kind == IK_STEP) return (t->act == 0 ? 28 + 14 + 84 + 14 + 28 : st_vol_w()) + 16;
  if (t->kind == IK_ACT && t->act == A_ARRANGE) return text_width("88 / 88", 24, 600, 0) + 16; return 0; }
static int st_word_fits(const char *s, float room, int px, int weight) { /* every word of it within the room (a wrap never cuts a word) */
  char w[256]; size_t n = 0; for (const char *p = s;; p++) { if (*p == ' ' || !*p) { w[n] = 0; if (n && text_width(w, px, weight, 0) > room) return 0; n = 0; if (!*p) break; } else if (n < sizeof w - 1) w[n++] = *p; } return 1; }
static SItem *si_add(SLay *L, int kind, int act, float x, float y, float w, float h, const char *lb, const char *val) {
  static SItem none; if (L->n >= 32) return &none; SItem *t = &L->it[L->n++]; memset(t, 0, sizeof *t); t->kind = kind; t->act = act; t->x = x; t->y = y; t->w = w; t->h = h; t->lb = lb; t->val = val; t->nl = 1;
  if (kind == IK_SW || kind == IK_TILE || !lb) return t;
  int small = kind == IK_ACT && h < 60, wt = small ? 600 : 500; const char *s = T(lb); t->room = small ? w - 40 : w - 56 - st_ctrl_w(t);
  if (text_width(s, 26, wt, 0) <= t->room) return t;
  if (kind == IK_STEP) { t->stack = 1; t->room = w - 56; t->h = 100; return t; } /* (its word over its control) */
  t->nl = 2; if (!small) t->h = 94; else t->h = 78; return t; }
/* a row of the card at y: its height (the next one 12 below it) */
static float si_row(SLay *L, int kind, int act, float y, const char *lb, const char *val) { return si_add(L, kind, act, 0, y, ST_W, kind == IK_ACT && act == A_RESET ? 48 : 64, lb, val)->h; }
static int st_no_trailer(void) { const Item *it = focused_of(&boards[0]); return it && !trailer_available(sb_meta_cached(it->type, it->id), it->id); }
static void st_layout(SLay *L, int cat, int confirm) {
  memset(L, 0, sizeof *L); L->cat = cat; L->confirm = confirm; const char *v[24], *lb[24]; int n;
  L->tl = text_wrap_count(confirm ? T("Reset everything?") : T(CAT_NAME[cat]), ST_W, 2, 32, 600, 0); if (L->tl < 1) L->tl = 1;
  float y = 92 + (L->tl - 1) * 40;
  if (confirm) { L->bodyY = y; L->bl = text_wrap_count(T(RESET_BODY), ST_W, 8, 24, 400, 0); y += L->bl * 32 + 18;
    y += si_row(L, IK_ACT, A_DORESET, y, "Reset", NULL) + 12; y += si_row(L, IK_ACT, A_CANCEL, y, "Cancel", NULL) + 12; L->h = y - 12 + 30; return; }
  switch (cat) {
  case C_COLOUR: n = settings_choices("accent", v, lb, 24);
    for (int i = 0; i < n && i < 2; i++) y += si_row(L, IK_OPT, 0, y, lb[i], v[i]) + 12;
    L->srcY = y + 4; y += 4 + 128 + 22; /* where the dynamic colours come from: the title's logo and its artwork, their colours */
    for (int i = 2; i < n; i++) { int j = i - 2; si_add(L, IK_SW, 0, 80.0f * (j % 5), y + 80.0f * (j / 5), 60, 60, lb[i], v[i])->ci = j; }
    y += 80.0f * ((n - 2 + 4) / 5) - 20 + 18; L->nameY = y; y += 32; L->h = y + 26; return;
  case C_LAYOUT: for (int i = 0; i < NLAY; i++) y += si_row(L, IK_OPT, 0, y, LAY_NAME[i], LAY_VAL[i]) + 12;
    y += si_row(L, IK_STEP, 0, y, "Size", NULL) + 12; y += si_row(L, IK_ACT, A_RESET, y, "Reset Home", NULL) + 12; break;
  case C_ROWS: y += si_row(L, IK_ACT, A_ARRANGE, y, "Arrange rows", NULL) + 12; if (home_rows_only()) y += si_row(L, IK_ACT, A_RESET, y, "Reset Home", NULL) + 12; break;
  case C_TRAILERS: { int off = !strcmp(store_get("bgTrailer", settings_look_default("bgTrailer")), "false");
    y += si_row(L, IK_SWITCH, 0, y, "On Home", NULL) + 12;
    L->whereY = y + 8; L->wl = text_wrap_count(T("Where"), ST_W, 2, 24, 500, 0); y += 8 + L->wl * 30 + 10;
    n = settings_choices("trailerPlace", v, lb, 2); L->tln = 1;
    for (int i = 0; i < n; i++) { SItem *t = si_add(L, IK_TILE, 0, 200.0f * i, y, 180, 104, lb[i], v[i]); t->off = off || (style_shown() == LY_UNFOLD && !strcmp(v[i], "bg")); /* (Unfold has no backdrop to play behind: there it is always in the unit, and the tiles say so) */ int m = text_wrap_count(T(lb[i]), 196, 2, 24, 700, 0); if (m > L->tln) L->tln = m; }
    y += 104 + 10 + L->tln * 30 + 22;
    if (!off && st_no_trailer()) { L->ntY = y; L->ntl = text_wrap_count(T("No trailer for this title"), ST_W, 2, 24, 500, 0); y += L->ntl * 30 + 14; } /* (the choice still saves) */
    float h = si_row(L, IK_STEP, 1, y, "Volume", NULL); L->it[L->n - 1].off = off; y += h + 12; break; }
  case C_SPOILERS: n = settings_choices("spoilers", v, lb, 3); for (int i = 0; i < n; i++) y += si_row(L, IK_OPT, 0, y, lb[i], v[i]) + 12;
    L->sampleY = y + 6; y += 6 + 214 + 14 + 36 + 2 * 32 + 12; break;
  case C_CLOCK: n = settings_choices("clockFormat", v, lb, 2); for (int i = 0; i < n; i++) y += si_row(L, IK_OPT, 0, y, lb[i], v[i]) + 12; break;
  case C_SAVER: n = settings_choices("ssDelay", v, lb, 5); for (int i = 0; i < n; i++) y += si_row(L, IK_OPT, 0, y, lb[i], v[i]) + 12; y += si_row(L, IK_ACT, A_SAVER, y, "Preview now", NULL) + 12; break;
  case C_APPLY: L->bodyY = y; L->bl = text_wrap_count(T(APPLY_BODY), ST_W, 4, 24, 400, 0); y += L->bl * 32 + 12; break;
  }
  L->h = y - 12 + 30; }
static void st_build(void) { st_layout(&SL, ED.cat, ED.confirm); }
static int st_first(void) { for (int i = 0; i < SL.n; i++) if (!SL.it[i].off) return i; return 0; }
static int st_kept_item(void) { const char *kv = st_kept(ED.cat); if (ED.cat == C_TRAILERS && style_shown() == LY_UNFOLD) kv = "card"; /* (Unfold: the one in effect) */ for (int i = 0; i < SL.n; i++) if (SL.it[i].val && !SL.it[i].off && !strcmp(SL.it[i].val, kv)) return i; return st_first(); }
static int st_act_item(int act) { for (int i = 0; i < SL.n; i++) if (SL.it[i].kind == IK_ACT && SL.it[i].act == act) return i; return st_first(); }
/* the next choice that way: Up / Down the nearest below or above (its column first), Left / Right on the same line */
static int st_find(int from, int k) {
  const SItem *a = &SL.it[from]; float ax = a->x + a->w / 2, ay = a->y + a->h / 2, bs = 1e9f; int best = -1;
  for (int i = 0; i < SL.n; i++) { if (i == from || SL.it[i].off) continue; const SItem *c = &SL.it[i]; float dx = c->x + c->w / 2 - ax, dy = c->y + c->h / 2 - ay, sc;
    if (k == K_UP || k == K_DOWN) { if (k == K_UP ? c->y + c->h > a->y + 1 : c->y < a->y + a->h - 1) continue; sc = fabsf(dy) + 0.6f * fabsf(dx); }
    else { if (fabsf(dy) > fmaxf(a->h, c->h) / 2 || (k == K_LEFT ? dx >= -1 : dx <= 1)) continue; sc = fabsf(dx); }
    if (sc < bs) { bs = sc; best = i; } }
  return best; }
static float st_rad(const SItem *t) { return t->kind == IK_TILE ? 18 : t->h / 2 < 32 ? t->h / 2 : 32; }
static void st_focus_box(const SItem *t, float *x, float *y, float *w, float *h, float *r, float *f) {
  if (t->kind == IK_SW) { *x = t->x - 7; *y = t->y - 7; *w = t->w + 14; *h = t->h + 14; *r = *w / 2; *f = 0; }
  else { *x = t->x; *y = t->y; *w = t->w; *h = t->h; *r = st_rad(t); *f = 1; } }
static void st_sel(int i) { if (i == ED.sel) return; ED.sel = i; ED.restAt = app_now(); sound_focus(); } /* (a tap as the focus moves, as everywhere) */
/* the card's words crossfading (and sliding 10 px the way the rail moved) while its height and place glide (0.22 s) */
static void st_fade_from(int dir) { SLo = SL; ED.cdir = dir; tween_set(&ED.cf, 0); tween_to(&ED.cf, 1, 0.24f, EASE_SNAP); }
static void st_set_cat(int c) { if (c == ED.cat) return; sound_focus(); int dir = st_stop(c) > st_stop(ED.cat) ? 1 : -1; st_build(); st_fade_from(dir);
  if (ED.cat == C_TRAILERS && btr_owns()) { fprintf(stderr, "[btr] studio: off the Trailers stop, the preview stops\n"); btr_key(0); } /* (leaving the Trailers stop: its preview ends) */
  ED.cat = c; if (c != C_APPLY) lastCat = c; tween_to(&ED.ry, (float)st_stop(c), 0.16f, EASE_SNAP); ED.restAt = app_now(); }
static void st_enter_card(void) { st_build(); int i = st_kept_item(); ED.inCard = 1; ED.sel = i; ED.restAt = app_now();
  /* the focus light travels from the rail's stop into the card (0.16 s) */
  float sx = ST_RX + ST_RW / 2 - (ST_CX + ST_IN) - 36, sy = st_stop_y((float)st_stop(ED.cat)) - ED.cy.v - 36, x, y, w, h, r, f; st_focus_box(&SL.it[i], &x, &y, &w, &h, &r, &f);
  tween_set(&ED.fx, sx); tween_set(&ED.fy, sy); tween_set(&ED.fw, 72); tween_set(&ED.fh, 72); tween_set(&ED.fr, 36); tween_set(&ED.ff, f); }
/* ---- Arrange rows: Home zoomed out. Home steps back and darkens; in its place every row it can have (the hidden ones
   too, faded, an eye struck through) stands one under the other at half size, each drawn by the person's own layout at
   the person's own size (Classic posters, Cinema's 16:9 shelf, Unfold's resting row, the live row's badges), its name
   big over it. Up / Down goes from row to row (the list keeps the selected one in the middle); OK picks it up (its
   plate lights and lifts, the others dim); Up / Down carries it, the one it passes sliding round it; OK sets it down,
   Back puts it back where it was picked up (ed_pick / ed_unpick). Right reaches its eye: OK there hides or shows it.
   The order is homeLayout (core/homeslots.c's rule), saved at each step as before. ---- */
static int ed_i(const char *key) { for (int i = 0; i < ED.ny; i++) if (!strcmp(ED.ykey[i], key)) return i; if (ED.ny >= MAXROWS + 3) return -1; snprintf(ED.ykey[ED.ny], sizeof ED.ykey[0], "%s", key); tween_set(&ED.yT[ED.ny], 0); tween_set(&ED.fT[ED.ny], 0); tween_set(&ED.eT[ED.ny], 0); return ED.ny++; } /* (a row's own motion, kept by its key: yT how far it still is from its place, fT selected, eT its eye) */
#define OV_S 0.5f      /* the rows, at half their size */
#define OV_TOP 150.0f  /* the list's top, under the top bar */
#define OV_BOT 926.0f  /* its foot, over the keys */
#define OV_NAME 52.0f  /* a row's name line over its cards */
/* Arrange rows: where a row comes from, at its name line's far end: "Built in" (the app's own rows: Continue Watching,
   Upcoming episodes, Live TV, For you) or the name of the addon its catalog is asked of (the longest address that
   starts its request) */
static const char *row_origin(const Row *r, char *buf, size_t cap) {
  if (!r->hasDef) return T("Built in"); buf[0] = 0; size_t best = 0; const cJSON *a; cJSON *l = sb_addons();
  cJSON_ArrayForEach(a, l) { char base[SB_ADDON_REQ + 256]; addon_base(a, base, sizeof base); size_t n = strlen(base); if (n > best && !strncmp(r->def.url, base, n)) { best = n; snprintf(buf, cap, "%s", addon_name(a)); } }
  if (!buf[0] && strstr(r->def.url, "cinemeta")) snprintf(buf, cap, "Cinemeta"); /* (signed out: Cinemeta's own, asked without being installed) */
  return buf[0] ? buf : NULL; }
#define OV_GAP 34.0f
static float ov_rh(const Row *r) { return OV_NAME + (row_h(r) - cards_dy(r)) * OV_S; } /* a row's height in the list (screen pixels) */
static int ov_row(const Board *b, int i) { const Row *r = &b->rows[i]; return !r->hidden && !r->filt && r->key[0]; }
static float ov_y(const Board *b, int upto) { float y = 0; for (int i = 0; i < upto && i < b->n; i++) if (ov_row(b, i)) y += ov_rh(&b->rows[i]) + OV_GAP; return y; }
/* the list's scroll: the selected row in the middle of the room, never past the list's ends */
static void ov_tick(Board *b, float dt) { if (!ED.arr || b->rowIdx >= b->n) { tween_tick(&ED.scroll, dt); return; }
  float view = OV_BOT - OV_TOP, tot = ov_y(b, b->n) - OV_GAP, fy = ov_y(b, b->rowIdx), fh = ov_rh(&b->rows[b->rowIdx]), want = fy - (view - fh) / 2;
  if (want > tot - view) want = tot - view; if (want < 0) want = 0;
  if (ED.ak.v < 0.02f) tween_set(&ED.scroll, want); else if (ED.scroll.to != want) tween_to(&ED.scroll, want, 0.28f, EASE_CSS_EASE); tween_tick(&ED.scroll, dt); }
/* the list: each row a small screen (its cards cut at its edges) under its name; the carried one drawn last, over all */
static void ov_draw(Board *b, float kk) { int rtl = app_rtl(), h0 = hit_count(); float s = OV_S, W = SB_W * s, ox = (SB_W - W) / 2, z = 1 + 0.08f * (1 - kk), lift = ED.lift.v;
  gfx_opacity_push(kk); gfx_scale_push(z, z, SB_W / 2, SB_H / 2); gfx_clip_push(0, OV_TOP - 44, SB_W, OV_BOT - OV_TOP + 44);
  for (int pass = 0; pass < 2; pass++) { float y = OV_TOP - ED.scroll.v;
    for (int i = 0; i < b->n; i++) { if (!ov_row(b, i)) continue; Row *r = &b->rows[i]; float rh = ov_rh(r), sy = y; y += rh + OV_GAP;
      int q = ed_i(r->key), me = i == b->rowIdx; float fk = q >= 0 ? ED.fT[q].v : 0, ek = q >= 0 ? ED.eT[q].v : 0, lk = me ? lift : 0; sy += q >= 0 ? ED.yT[q].v : 0;
      if ((pass == 1) != (lk > 0.001f)) continue; if (sy > OV_BOT + 30 || sy + rh < OV_TOP - 70) continue;
      float px = ox - 28 - 8 * lk, pw = W + 56 + 16 * lk, py = sy - 10 - 4 * lk, ph = rh + 14 + 8 * lk;
      if (lk > 0.001f) gfx_offset_push(0, -6 * lk);
      if (fk > 0.004f) { /* the selected row: a plate of glass behind it; picked up: brighter, ringed, its shadow under it */
        if (lk > 0.001f) gfx_shadow(px, py + 22 * lk, pw, ph, 28, 50, BLACK_A((int)(180 * lk)));
        gfx_rrect(px, py, pw, ph, 28, RGBA(36, 34, 50, (int)((150 + 90 * lk) * fk))); gfx_rrect(px, py, pw, ph, 28, WHITE_A((int)((12 + 14 * lk) * fk)));
        gfx_ring(px, py, pw, ph, 28, 2, WHITE_A((int)((60 + 180 * lk) * fk))); }
      float dk = (float)r->dim; if (q >= 0 && q < MAXROWS + 3) { tween_to(&ED.dT[q], r->dim ? 1 : 0, 0.32f, EASE_CSS_EASE); tween_tick(&ED.dT[q], app_dt()); dk = ED.dT[q].v; } /* (hidden or shown: eased, never a jump) */
      float ra = (1 - 0.7f * dk) * (me ? 1 : 1 - 0.5f * lift), n0 = 0.78f - 0.28f * dk, na = (n0 + (1 - n0) * fk) * (me ? 1 : 1 - 0.4f * lift);
      /* its name; selected: the grip after it (carried: the two ways it can go); at the far end its eye, "Hidden" before it */
      float my = sy + OV_NAME / 2 - 4, in = 24, nx = rtl ? ox + W - in : ox + in, tw = text_draw(T(r->title), nx, my - text_line_height(30) / 2.0f, 30, 700, WHITE_A((int)(255 * na)), -0.3f, W - 300, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      if (fk > 0.003f) { float gx = rtl ? nx - tw - 18 - 26 : nx + tw + 18; gfx_opacity_push(fk);
        if (lk > 0.5f) { icon_draw("k_up", rtl ? gx - 32 : gx, my - 13, 26, WHITE_A(245)); icon_draw("k_down", rtl ? gx : gx + 32, my - 13, 26, WHITE_A(245)); } else icon_draw("st_grip", gx, my - 13, 26, WHITE_A(170));
        gfx_opacity_pop(); }
      { float ev = fmaxf(fk, dk), ea = fmaxf(fk, (0.6f + 0.4f * fk) * dk); if (ea > 0.003f) { float ec = rtl ? ox + in + 22 : ox + W - in - 22; gfx_opacity_push(ea * (me ? 1 : 1 - 0.4f * lift));
          float pt = q >= 0 && q < MAXROWS + 3 ? (float)((app_now() - ED.hidAt[q]) / 0.36) : 2, pop = pt >= 0 && pt < 1 ? sinf(pt * 3.14159f) * (1 - pt) : 0, es = 1 + 0.3f * pop; /* (turned: the eye pops) */
          gfx_scale_push(es * (0.85f + 0.15f * ev), es * (0.85f + 0.15f * ev), ec, my);
          gfx_circle(ec, my, 22, RGBA(18, 19, 25, 220)); gfx_circle(ec, my, 22, WHITE_A((int)(24 + 40 * ek))); if (ek > 0.003f) gfx_ring(ec - 22, my - 22, 44, 44, 22, 2.5f, WHITE_A((int)(255 * ek)));
          if (dk < 0.997f) icon_draw("eye", ec - 12, my - 12, 24, WHITE_A((int)(240 * (1 - dk)))); if (dk > 0.003f) icon_draw("eyeOff", ec - 12, my - 12, 24, WHITE_A((int)(170 * dk))); /* (the one crossing into the other) */
          gfx_scale_pop();
          if (dk > 0.003f) { float so = 14 * (1 - dk); gfx_opacity_push(dk); text_draw(T("Hidden"), rtl ? ec + 22 + 14 - so : ec - 22 - 14 + so, my - text_line_height(22) / 2.0f, 22, 600, WHITE_A(190), 0, 0, rtl ? ALIGN_LEFT : ALIGN_RIGHT); gfx_opacity_pop(); } /* (sliding out from the eye) */
          gfx_opacity_pop(); }
        /* where it comes from: a quiet tag at the far end, moved aside for the eye (and "Hidden") as they come */
        { char ob[96]; const char *og = row_origin(r, ob, sizeof ob); if (og) { float hw = (text_width(T("Hidden"), 22, 600, 0) + 14) * fminf(1, 2 * dk), sh = (44 + 14) * ev + hw, /* (out of "Hidden"'s way in the first half of its fade: never over it) */ tw2 = text_width(og, 20, 600, 0.2f), cw = tw2 + 28, ch = 34, end = rtl ? ox + in + sh : ox + W - in - sh, cx = rtl ? end : end - cw;
          gfx_opacity_push(na * (me ? 1 : 1 - 0.4f * lift)); gfx_rrect(cx, my - ch / 2, cw, ch, ch / 2, WHITE_A(18)); gfx_ring(cx, my - ch / 2, cw, ch, ch / 2, 1, WHITE_A(30)); text_draw(og, cx + 14, my - text_line_height(20) / 2.0f, 20, 600, WHITE_A(170), 0.2f, 0, ALIGN_LEFT); gfx_opacity_pop(); } } }
      /* the row itself, as Home draws it, smaller */
      gfx_clip_push(ox, sy + OV_NAME - 6, W, rh - OV_NAME + 6); gfx_offset_push(ox, sy + OV_NAME - cards_dy(r) * s); gfx_scale_push(s, s, 0, 0);
      ovNoTitle = 1; row_draw0(b, r, i, 0, 1, ra); ovNoTitle = 0; gfx_scale_pop(); gfx_offset_pop(); gfx_clip_pop();
      if (lk > 0.001f) gfx_offset_pop(); } }
  gfx_clip_pop(); gfx_scale_pop(); gfx_opacity_pop(); hit_trim(h0); } /* (the small cards take no pointer: the keys arrange) */
static void arr_load(void) { /* the slots again (a row moved or hidden): each one's hidden fade and eye pop carried over by its key; opened: each row as it is, no fading */
  static char ok[MAXROWS + 3][80]; static Tween ot[MAXROWS + 3]; static double oh[MAXROWS + 3]; int on = ED.nsl < MAXROWS + 3 ? ED.nsl : MAXROWS + 3;
  for (int i = 0; i < on; i++) { snprintf(ok[i], sizeof ok[i], "%s", ED.sl[i].key); ot[i] = ED.dT[i]; oh[i] = ED.hidAt[i]; }
  ED.nsl = board_home_slots(ED.sl, MAXROWS + 3);
  for (int i = 0; i < ED.nsl && i < MAXROWS + 3; i++) { int f = -1; if (ED.arr) for (int j = 0; j < on && f < 0; j++) if (!strcmp(ok[j], ED.sl[i].key)) f = j;
    if (f >= 0) { ED.dT[i] = ot[f]; ED.hidAt[i] = oh[f]; } else { tween_set(&ED.dT[i], ED.sl[i].hidden ? 1 : 0); ED.hidAt[i] = -10; } } }
static int arr_slot(const char *key) { for (int i = 0; i < ED.nsl; i++) if (!strcmp(ED.sl[i].key, key)) return i; return -1; }
static void arr_save(void) { /* homeLayout: the keys in order, the hidden ones */
  cJSON *o = cJSON_CreateObject(), *ord = cJSON_AddArrayToObject(o, "o"), *hid = cJSON_AddArrayToObject(o, "h");
  for (int i = 0; i < ED.nsl; i++) { if (!ED.sl[i].key[0]) continue; cJSON_AddItemToArray(ord, cJSON_CreateString(ED.sl[i].key)); if (ED.sl[i].hidden) cJSON_AddItemToArray(hid, cJSON_CreateString(ED.sl[i].key)); }
  char *t = cJSON_PrintUnformatted(o); cJSON_Delete(o); if (t) { store_set("homeLayout", t); free(t); } }
/* Home's rows made again from the order as it is now, the selection on the row of that key (it does not move on screen:
   the layouts' pages are put, not glided) */
static void arr_reflow(Board *b, const char *key) { char k[80]; snprintf(k, sizeof k, "%s", key ? key : "");
  board_home_relayout(); arr_load(); for (int i = 0; i < b->n; i++) if (k[0] && !strcmp(b->rows[i].key, k) && !b->rows[i].hidden) b->rowIdx = i;
  if (b->rowIdx >= b->n || b->rows[b->rowIdx].hidden) { int n = first_visible_row(b, 0, 1); b->rowIdx = n >= 0 ? n : 0; }
  int a = b->rowIdx < b->n ? arr_slot(b->rows[b->rowIdx].key) : -1; ED.ai = a >= 0 ? a : 0; LS.snap = 1; arrSnap = 1; }
static void arr_sync(Board *b) { int a = b->rowIdx < b->n ? arr_slot(b->rows[b->rowIdx].key) : -1; if (a >= 0) ED.ai = a; }
static void arr_enter(Board *b) { char fk[80]; snprintf(fk, sizeof fk, "%s", b->rowIdx < b->n ? b->rows[b->rowIdx].key : "");
  editAll = 1; ED.ny = 0; arr_reflow(b, fk); ED.arr = 1; ED.eye = 0; ED.picked = 0; ED.arrAt = app_now(); tween_set(&ED.lift, 0); sound_play(SND_TAB); fprintf(stderr, "[home] arrange rows: %d\n", ED.nsl); }
/* a row carried: its move applies only on OK; Back (or leaving) puts the order back as it was when it was picked up */
static char *pickSnap; static char pickKey[80];
static void ed_pick(void) { free(pickSnap); pickSnap = strdup(store_kept("homeLayout", "")); snprintf(pickKey, sizeof pickKey, "%s", ED.sl[ED.ai].key); ED.picked = 1; tween_to(&ED.lift, 1, 0.16f, EASE_SNAP); }
static void ed_unpick(int keep) { if (!ED.picked) return; ED.picked = 0; tween_to(&ED.lift, 0, 0.16f, EASE_SNAP);
  if (!keep && pickSnap && strcmp(pickSnap, store_kept("homeLayout", ""))) { store_set("homeLayout", pickSnap); arr_reflow(&boards[0], pickKey); app_edit_kick(-1, 0.6f); } /* (back where it was) */
  free(pickSnap); pickSnap = NULL; }
static void arr_leave(Board *b) { ed_unpick(0); ED.arr = 0; ED.eye = 0; editAll = 0; char fk[80]; snprintf(fk, sizeof fk, "%s", b->rowIdx < b->n ? b->rows[b->rowIdx].key : ""); arr_reflow(b, fk); app_edit_kick(1, 0.6f); /* Home as it will be: the hidden rows gone, its focus on the same row (the first one when that row was hidden) */
  hero_soon(b, hs_ms(b)); }
/* the carried row one place up or down: past the next row Home shows (a row with nothing to show yet keeps its place in
   the order beside it) */
static void arr_move(Board *b, int dir) { int n = first_visible_row(b, b->rowIdx + dir, dir), i = ED.ai, j = n >= 0 ? arr_slot(b->rows[n].key) : -1;
  if (n < 0 || i < 0 || j < 0 || i >= ED.nsl) { nudge_start(&b->nudge, dir > 0 ? K_DOWN : K_UP); return; }
  float hC = ov_rh(&b->rows[b->rowIdx]) + OV_GAP, hP = ov_rh(&b->rows[n]) + OV_GAP; char pk[80]; snprintf(pk, sizeof pk, "%s", b->rows[n].key);
  HomeSlot t = ED.sl[i]; if (j > i) memmove(&ED.sl[i], &ED.sl[i + 1], sizeof t * (size_t)(j - i)); else memmove(&ED.sl[j + 1], &ED.sl[j], sizeof t * (size_t)(i - j)); ED.sl[j] = t; ED.ai = j; arr_save();
  { int q = ed_i(pk); if (q >= 0) { tween_set(&ED.yT[q], hC * dir); tween_to(&ED.yT[q], 0, 0.26f, EASE_CSS_EASE); } q = ed_i(t.key); if (q >= 0) { tween_set(&ED.yT[q], -hP * dir); tween_to(&ED.yT[q], 0, 0.26f, EASE_CSS_EASE); } } /* (both glide from where they stood: the one passed round the carried one) */
  arr_reflow(b, t.key); app_edit_kick(dir, 0.6f); sound_play(SND_FOCUS); }
static int arr_key(Board *b, int k) {
  arr_sync(b); if (ED.ai >= ED.nsl) ED.ai = ED.nsl ? ED.nsl - 1 : 0;
  if (!ED.nsl || b->rowIdx >= b->n) { if (k == K_BACK) { arr_leave(b); sound_play(SND_TAB); } return 1; }
  if (ED.picked) {
    if (k == K_UP || k == K_DOWN) arr_move(b, k == K_DOWN ? 1 : -1);
    else if (k == K_OK) { ed_unpick(1); sound_play(SND_TOGGLE); } /* set down: the move applies */
    else if (k == K_BACK) { ed_unpick(0); sound_play(SND_TAB); } /* put back: as it was */
    else nudge_start(&b->nudge, k);
    return 1; }
  if (k == K_UP || k == K_DOWN) { int d = k == K_DOWN ? 1 : -1, n = first_visible_row(b, b->rowIdx + d, d); if (n >= 0) { uf_carry(b, b->rowIdx, n); b->rowIdx = n; arr_sync(b); hero_soon(b, hs_ms(b)); sound_play(SND_FOCUS); } else nudge_start(&b->nudge, k); } /* (from row to row, as on Home) */
  else if (k == (app_rtl() ? K_LEFT : K_RIGHT)) { HomeSlot *sl = &ED.sl[ED.ai]; char key[80]; snprintf(key, sizeof key, "%s", sl->key); sl->hidden = !sl->hidden; int hid = sl->hidden; if (ED.ai < MAXROWS + 3) ED.hidAt[ED.ai] = app_now(); arr_save(); arr_reflow(b, key); app_edit_kick(hid ? -1 : 1, 0.75f); sound_play(SND_TOGGLE); } /* (Right: hidden or shown at once, where it stands) */
  else if (k == K_OK) { ed_pick(); sound_play(SND_HOLD); }
  else if (k == K_BACK) { arr_leave(b); sound_play(SND_TAB); }
  return 1; }
/* ---- open, close, keep ---- */
static int edFromSet; /* opened from Settings: closing goes back there */
void homeedit_open(void) { Board *b = &boards[0]; if (!home_edit_available() || ED.on || SCR != SCR_HOME || !b->built) return;
  if (first_visible_row(b, 0, 1) < 0) { edFromSet = 0; settings_open_look_list(); return; } /* nothing on Home to show it on: the plain list instead of an empty studio */
  int c = home_rows_only() ? C_ROWS : edFromSet ? C_LAYOUT : lastCat; ED.on = 1; ED.cat = c; ED.inCard = 0; ED.confirm = 0; ED.arr = 0; ED.picked = 0; ED.eye = 0; ED.openAt = ED.restAt = app_now();
  tween_set(&ED.ry, (float)st_stop(c)); tween_set(&ED.cf, 1); SLo.n = 0; st_build(); tween_set(&ED.ch, SL.h); tween_set(&ED.cy, st_card_y(c, SL.h)); tween_set(&ED.inK, 0); tween_set(&ED.rk, 0);
  topnav_release(); accent_fade_time(0.24f); sound_play(SND_TAB); fprintf(stderr, "[home] studio: %s\n", CAT_NAME[c]); }
void homeedit_open_home(void) { ED.pending = 1; edFromSet = 1; app_go(SCR_HOME, NULL, 1); }
int homeedit_on(void) { return ED.on; }
void homeedit_home_tick(void) { static int dev = -1; static double devAt; if (dev < 0) { const char *e = getenv("SB_HOMEEDIT"); dev = e != NULL; devAt = e ? atof(e) : 0; } if (dev && app_now() >= devAt && devAt >= 0) { ED.pending = 1; devAt = -1; } /* (development: SB_HOMEEDIT=<seconds> opens it then) */
  if (ED.pending && SCR == SCR_HOME && !app_overlay && boards[0].built) { ED.pending = 0; homeedit_open(); } }
/* closing: Back on the rail or yellow (opened from Settings: back there), or Apply (always Home, as it is seen): the rail and
   card leave (0.16 s), the top bar's pill and the tabs' words come back (0.2 s), Home's own focus grows back from its quiet
   ring (ED.rest) and its motion and trailers go on with their own timing */
static void st_finish(Board *b, int apply) { if (!ED.on) return; if (ED.arr) arr_leave(b);
  if (ED.cat == C_TRAILERS && btr_owns()) { fprintf(stderr, "[btr] studio: closed, the preview stops\n"); btr_key(0); } /* (its preview ends with it) */
  ED.on = 0; ED.inCard = 0; ED.confirm = 0;
  store_preview_clear(); accent_scope(NULL, NULL, NULL); accent_fade_time(0); app_clock_refresh(); sound_play(apply ? SND_TOGGLE : SND_TAB); /* (every preview gone: the kept values) */
  fprintf(stderr, "[home] studio: %s\n", apply ? "apply" : "closed");
  if (apply) { edFromSet = 0; app_edit_kick(1, 0.6f); return; } /* (Apply: Home, exactly as seen) */
  if (edFromSet) { edFromSet = 0; extern float topnav_editk; tween_set(&ED.pill, 0); tween_set(&ED.rk, 0); tween_set(&ED.ak, 0); topnav_editk = 0; app_go(SCR_SET, NULL, 1); } } /* (opened from Settings: back on its row there; its own animations run on Home only, settled now) */
static void st_leave_quiet(void) { if (!ED.on) return; extern float topnav_editk; if (ED.arr) { ed_unpick(0); ED.arr = 0; editAll = 0; board_home_relayout(); } ED.on = 0; ED.inCard = 0; ED.confirm = 0; edFromSet = 0;
  store_preview_clear(); accent_scope(NULL, NULL, NULL); accent_fade_time(0); app_clock_refresh(); tween_set(&ED.pill, 0); tween_set(&ED.rk, 0); tween_set(&ED.ak, 0); topnav_editk = 0; }
static void st_close(Board *b) { st_finish(b, 0); }
static void st_reset_all(Board *b) { store_preview_clear(); store_set("homeLayout", "");
  if (!home_rows_only()) { static const char *const K[] = { "accent", "clockFormat", "spoilers", "ssDelay", "bgTrailer", "trailerPlace", "bgTrailerVol" }; store_set("homeScale", "100"); store_set("homeStyle", "0"); for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) store_set(K[i], settings_look_default(K[i])); }
  board_home_relayout(); int n = first_visible_row(b, 0, 1); if (b->rowIdx >= b->n || b->rows[b->rowIdx].shelved) b->rowIdx = n >= 0 ? n : 0; app_edit_kick(-1, 1); fprintf(stderr, "[home] studio: reset\n"); }
static void st_scale(Board *b, int k) { int v = atoi(store_get("homeScale", "100")), mx = scale_max(); if (v < 40 || v > 130) v = 100; if (v > mx) v = mx; v += (k == K_RIGHT ? 10 : -10); if (v < 40 || v > mx) { nudge_start(&b->nudge, k); return; } char t[8]; snprintf(t, sizeof t, "%d", v); store_set("homeScale", t); board_home_rescale(); app_edit_kick(k == K_RIGHT ? 1 : -1, 1); sound_play(SND_TOGGLE); }
static void st_volume(Board *b, int k) { const char *v[10]; int n = settings_choices("bgTrailerVol", v, NULL, 10), ci = 0; const char *cur = store_get("bgTrailerVol", settings_look_default("bgTrailerVol")); for (int i = 0; i < n; i++) if (!strcmp(v[i], cur)) ci = i;
  int nx = ci + (k == K_RIGHT ? 1 : -1); if (nx < 0 || nx >= n) { nudge_start(&b->nudge, k); return; } store_set("bgTrailerVol", v[nx]); btr_volume_apply(); sound_play(SND_TOGGLE); } /* (heard at once on the trailer playing) */
static void st_commit(Board *b, const SItem *t) { const char *key = CAT_KEY[ED.cat]; if (!key || !t->val) return; store_preview(key, NULL);
  if (!strcmp(store_kept(key, st_def(ED.cat)), t->val)) { nudge_start(&b->nudge, K_OK); return; } store_set(key, t->val); app_edit_kick(1, 0.8f); sound_play(SND_TOGGLE); }
static int edit_key(Board *b, int k) {
  if (k == K_YELLOW) { st_close(b); return 1; } /* (the key that opened it closes it, from anywhere in it) */
  if (ED.arr) return arr_key(b, k);
  if (!ED.inCard) { int c[NCATS], n = st_cats(c), s = st_stop(ED.cat);
    if (ED.cat == C_APPLY && (k == K_OK || k == K_LEFT)) { st_finish(b, 1); return 1; } /* Apply: everything kept, back to Home as it is */
    if (k == K_UP || k == K_DOWN) { int j = s + (k == K_DOWN ? 1 : -1); if (j >= 0 && j < n) st_set_cat(c[j]); else nudge_start(&b->nudge, k); } /* (no wrap, no way out to the top bar) */
    else if (k == K_OK && ED.cat == C_ROWS && !home_rows_only()) arr_enter(b);
    else if (k == K_OK || k == K_LEFT) { st_enter_card(); sound_play(SND_FOCUS); } /* (toward Home) */
    else if (k == K_BACK) st_close(b);
    else nudge_start(&b->nudge, k);
    return 1; }
  st_build(); if (ED.sel >= SL.n || SL.it[ED.sel].off) ED.sel = st_first(); SItem *t = &SL.it[ED.sel];
  if (k == K_BACK) { if (ED.confirm) { st_fade_from(0); ED.confirm = 0; st_build(); st_sel(st_act_item(A_RESET)); } else { ED.inCard = 0; ED.confirm = 0; } sound_play(SND_TAB); return 1; } /* (to the rail: an unkept preview is undone) */
  if ((k == K_LEFT || k == K_RIGHT) && t->kind == IK_STEP) { if (t->act == 0) st_scale(b, k); else st_volume(b, k); return 1; } /* (each step kept at once) */
  if (k == K_OK) {
    if (t->kind == IK_OPT || t->kind == IK_SW || t->kind == IK_TILE) st_commit(b, t);
    else if (t->kind == IK_SWITCH) { int on = strcmp(store_get("bgTrailer", settings_look_default("bgTrailer")), "false") != 0; store_set("bgTrailer", on ? "false" : "true"); btr_key(0); app_edit_kick(on ? -1 : 1, 0.7f); sound_play(SND_TOGGLE); } /* (off: any preview stops) */
    else if (t->kind == IK_ACT) {
      if (t->act == A_ARRANGE) arr_enter(b);
      else if (t->act == A_RESET) { st_fade_from(0); ED.confirm = 1; st_build(); ED.sel = st_act_item(A_CANCEL); ED.restAt = app_now(); } /* "Reset everything?": Cancel first */
      else if (t->act == A_DORESET) { st_fade_from(0); st_reset_all(b); ED.confirm = 0; st_build(); ED.sel = st_act_item(A_RESET); sound_play(SND_TOGGLE); }
      else if (t->act == A_CANCEL) { st_fade_from(0); ED.confirm = 0; st_build(); ED.sel = st_act_item(A_RESET); }
      else if (t->act == A_SAVER) saver_preview(); } /* (the real one: any key ends it, the focus still here) */
    else nudge_start(&b->nudge, k);
    return 1; }
  if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) { int j = st_find(ED.sel, k);
    if (j >= 0) st_sel(j); else if (k == K_RIGHT && !ED.confirm) { ED.inCard = 0; sound_focus(); } else nudge_start(&b->nudge, k); } /* (toward the edge from the last column: the rail) */
  return 1; }
/* the studio's trailer: the real one of the title Home is on, in the place focused (Behind Home / In the poster: previewed
   through trailerPlace), while the Trailers stop is open: at once in its card, after 0.35 s on the rail (browsing past the
   stop starts nothing); it ends on leaving the stop or the studio */
const Item *homeedit_trailer_item(float *wait) { Board *b = &boards[0]; if (wait) *wait = ED.inCard ? 0.01f : 0.35f;
  if (!ED.on || ED.arr || ED.confirm || ED.cat != C_TRAILERS || SCR != SCR_HOME) return NULL; return focused_of(b); }
/* a key that stays on the Trailers stop never stops its preview: every move in its card, Back to its rail stop, into its card */
int homeedit_keeps_trailer(int key) { if (!ED.on || ED.arr || ED.confirm || ED.cat != C_TRAILERS) return 0;
  if (ED.inCard) return (key >= K_LEFT && key <= K_DOWN) || key == K_BACK; return key == K_LEFT; }
/* the previews: the focused choice shown in place of the kept one (Layout: once the focus has rested 180 ms) */
static void st_previews(Board *b) {
  static char seenAcc[24], seenClk[8], seenScope[SB_ID]; const char *want = NULL;
  if (!ED.on) { snprintf(seenAcc, sizeof seenAcc, "%s", store_get("accent", "graphite")); snprintf(seenClk, sizeof seenClk, "%s", store_get("clockFormat", "24")); seenScope[0] = 0; return; } /* (closed: the rest of the app's own; closing put the kept values back) */
  if (ED.on && ED.inCard && !ED.confirm && !ED.arr && ED.sel < SL.n) { const SItem *t = &SL.it[ED.sel]; if ((t->kind == IK_OPT || t->kind == IK_SW || t->kind == IK_TILE) && t->val) want = t->val; }
  for (int c = 0; c < NCATS; c++) { if (!CAT_KEY[c]) continue; const char *w = c == ED.cat ? want : NULL;
    if (c == C_LAYOUT && w && app_now() - ED.restAt < 0.18) continue; /* (quick browsing never re-flows Home) */
    store_preview(CAT_KEY[c], w); }
  /* the accent: a swatch at once (0.24 s); the dynamic ones with the colours of the title Home is on */
  const char *a = store_get("accent", "graphite"); const Item *it = focused_of(b); int dyn = ED.on && want && ED.cat == C_COLOUR && accent_dynamic() && it; char sc[SB_ID]; snprintf(sc, sizeof sc, "%s", dyn ? it->id : "");
  if (strcmp(a, seenAcc) || strcmp(sc, seenScope)) { snprintf(seenAcc, sizeof seenAcc, "%s", a); snprintf(seenScope, sizeof seenScope, "%s", sc);
    if (dyn) { char pu[512], lu[512]; accent_scope(it->id, sb_poster_of(it, pu, sizeof pu), sb_logo_of(it, lu, sizeof lu)); } else accent_scope(NULL, NULL, NULL); }
  const char *cf = store_get("clockFormat", "24"); if (strcmp(cf, seenClk)) { int first = !seenClk[0]; snprintf(seenClk, sizeof seenClk, "%s", cf); if (!first) { app_clock_refresh(); if (ED.on) app_clock_flash(); } } }
void edit_tick(float dt) {
  Board *b = &boards[0]; double now = app_now(); extern float topnav_editk; extern const char *topnav_edit_label;
  tween_to(&ED.pill, ED.on ? 1 : 0, 0.2f, EASE_LINEAR); tween_tick(&ED.pill, dt); topnav_editk = ED.pill.v; topnav_edit_label = ED.arr || ED.ak.to > 0.5f ? "Arrange rows" : "Home Studio"; /* (the Settings + Search pill makes way, the capsule says what this is) */
  if (ED.on) { if (now - ED.openAt >= 0.06) tween_to(&ED.rk, 1, 0.28f, EASE_SNAP); } else tween_to(&ED.rk, 0, 0.16f, EASE_CSS_EASEIN); tween_tick(&ED.rk, dt); /* in 40 px from the edge after the pill starts; out quicker */
  { float at = ED.on && ED.arr ? 1 : 0; if (ED.ak.to != at) tween_to(&ED.ak, at, at > 0 ? 0.38f : 0.3f, EASE_CSS_EASE); ov_tick(b, dt); tween_tick(&ED.ak, dt); } /* (Home steps back into the list, and out of it) */
  tween_tick(&ED.ry, dt); tween_tick(&ED.cf, dt); tween_tick(&ED.lift, dt);
  for (int i = 0; i < ED.ny; i++) { tween_tick(&ED.yT[i], dt); int f = ED.arr && ED.ai < ED.nsl && !strcmp(ED.ykey[i], ED.sl[ED.ai].key); tween_to(&ED.fT[i], f ? 1 : 0, 0.16f, EASE_SNAP); tween_tick(&ED.fT[i], dt); tween_to(&ED.eT[i], f && ED.eye ? 1 : 0, 0.16f, EASE_SNAP); tween_tick(&ED.eT[i], dt); }
  { float in = ED.on && ED.inCard ? 1 : 0; tween_to(&ED.inK, in, 0.16f, EASE_SNAP); tween_tick(&ED.inK, dt); }
  tween_to(&ED.rest, ED.on ? 1 : 0, 0.24f, EASE_SNAP); tween_tick(&ED.rest, dt); /* Home's focus: quiet while the studio is open, back to its own as it closes */
  if (!ED.on && ED.rk.v <= 0.001f) { st_previews(b); return; }
  st_build(); if (ED.sel >= SL.n || SL.it[ED.sel].off) ED.sel = st_first();
  { float y = st_card_y(ED.cat, SL.h); if (ED.ch.to != SL.h) tween_to(&ED.ch, SL.h, 0.22f, EASE_SNAP); if (ED.cy.to != y) tween_to(&ED.cy, y, 0.22f, EASE_SNAP); tween_tick(&ED.ch, dt); tween_tick(&ED.cy, dt); } /* (the card's height and place follow its category) */
  if (ED.inCard && ED.sel < SL.n) { float x, y, w, h, r, f; st_focus_box(&SL.it[ED.sel], &x, &y, &w, &h, &r, &f); tween_to(&ED.fx, x, 0.16f, EASE_SNAP); tween_to(&ED.fy, y, 0.16f, EASE_SNAP); tween_to(&ED.fw, w, 0.16f, EASE_SNAP); tween_to(&ED.fh, h, 0.16f, EASE_SNAP); tween_to(&ED.fr, r, 0.16f, EASE_SNAP); tween_to(&ED.ff, f, 0.16f, EASE_SNAP); }
  tween_tick(&ED.fx, dt); tween_tick(&ED.fy, dt); tween_tick(&ED.fw, dt); tween_tick(&ED.fh, dt); tween_tick(&ED.fr, dt); tween_tick(&ED.ff, dt);
  { int on = strcmp(store_get("bgTrailer", "true"), "false") != 0; tween_to(&ED.swk, on ? 1 : 0, 0.16f, EASE_SNAP); tween_tick(&ED.swk, dt); }
  st_previews(b); }
/* ---- drawing ---- */
/* the rail's and the card's glass: the top bar's own liquid glass, one to one (core/app.c lg_glass: the page behind them,
   blurred once whenever it changes, bent at the edges, the wandering light and rim); a seed each for their own wander */
static GLuint hdGlass; /* the demo's own glass: Home's picture blurred (Settings' page is behind the real one then) */
static void st_glass(float x, float y, float w, float h, float r, float a, int seed) { if (a <= 0.003f) return; extern void app_liquid_glass(float, float, float, float, float, float, int);
  if (hdGlass) lglass_liquid(hdGlass, x, y, w, h, r, x / SB_W, 1 - y / SB_H, (x + w) / SB_W, 1 - (y + h) / SB_H, a, 0, seed, 0); else app_liquid_glass(x, y, w, h, r, a, seed);
  gfx_rrect(x, y, w, h, r, col_alpha(PAGE | 0xff000000u, (seed == 5 ? 0.5f : 0.3f) * a)); } /* (a darker pane under the words, as the sheets' glass has: they read on any picture) */
int homeedit_glass(void) { return ED.on || ED.rk.v > 0.001f; }
/* Home's focus while the studio is open: a quiet ring (3 px, 50 % white). k (ED.rest) glides it both ways: the layouts' 5 px
   white ring thinning into it as the studio opens and growing back as it closes; Classic's lifted card has no ring of
   its own, so there the quiet ring fades in and out as the lift goes and comes */
static void st_rest_ring(float x, float y, float w, float h, float r, int ring) { float k = ED.rest.v; if (k <= 0.003f) return;
  if (ring) gfx_ring_out(x - 4, y - 4, w + 8, h + 8, r + 4, 5 - 2 * k, WHITE_A((int)(255 - 127 * k)));
  else gfx_ring_out(x - 4, y - 4, w + 8, h + 8, r + 4, 3, WHITE_A((int)(128 * k))); }
static int st_dark_on(uint32_t c) { int R = (c >> 16) & 255, G = (c >> 8) & 255, B = c & 255; return 0.299f * R + 0.587f * G + 0.114f * B > 170; }
/* Trailers' two tiles: Home in small, showing where the trailer plays, moving. The title Home is on lends its real
   backdrop (the picture the page already holds: nothing new is fetched). A loop of 5.2 s: the page at rest, then the
   trailer "playing" (the picture brightens and drifts), then back. Behind Home: the whole picture behind the page comes
   alive, the words give way, the cards stay. In the poster: the focused poster grows into a 16:9 card and plays, its
   neighbours making room (Unfold: the unit's picture plays, nothing grows). The focused tile starts its loop when the
   focus lands on it, and a line runs along its foot while the real trailer is still on its way. A dozen quads and one
   or two pictures a tile */
static void st_mini_art(GLuint t, float asp, float x, float y, float w, float h, float r, float z, float pan, uint32_t tint) {
  if (!t || asp <= 0) { gfx_rrect_v(x, y, w, h, r, col_alpha(RGB(92, 98, 124), ((tint >> 24) & 255) / 255.0f * (tint & 255) / 255.0f), col_alpha(RGB(40, 42, 58), ((tint >> 24) & 255) / 255.0f * (tint & 255) / 255.0f)); return; } /* (no picture yet: a plain sky) */
  float ba = w / h, u0 = 0, v0 = 0, u1 = 1, v1 = 1; if (asp > ba) { float q = ba / asp; u0 = (1 - q) * 0.5f; u1 = u0 + q; } else { float q = asp / ba; v0 = (1 - q) * 0.3f; v1 = v0 + q; }
  float lim = (1 - 1 / z) / 2; pan = clampf(pan, -lim, lim); float cu = (u0 + u1) / 2 + pan * (u1 - u0), cv = (v0 + v1) / 2, hu = (u1 - u0) / 2 / z, hv = (v1 - v0) / 2 / z;
  gfx_image(t, x, y, w, h, r, tint, cu - hu, cv - hv, cu + hu, cv + hv); }
static void st_mini_bars(float x, float y, float a) { if (a <= 0.01f) return; double t = app_now(); gfx_rrect(x - 4, y - 3, 22, 18, 5, RGBA(12, 11, 17, (int)(170 * a)));
  for (int i = 0; i < 3; i++) { float k = 0.5f + 0.5f * sinf((float)(t * 5.2 + i * 1.9)), bh = 4 + 7 * k; gfx_rrect(x + i * 5, y + 12 - bh, 3, bh, 1.5f, WHITE_A((int)(240 * a))); } }
static void st_mini(Board *b, const SItem *t, float X, float Y, int uf, int rtl, float a) {
  const Item *it = focused_of(b); char bu[512] = ""; float asp = 0; GLuint bt = 0; if (it && sb_bg_mid(it, bu, sizeof bu)[0] && img_loaded(bu)) bt = img_get(bu, 1280, 720, &asp); /* (only the picture Home already has) */
  int bg = !strcmp(t->val, "bg"), foc = ED.inCard && ED.sel < SL.n && SL.it[ED.sel].kind == IK_TILE && !strcmp(SL.it[ED.sel].val, t->val);
  double now = app_now(); float p = t->off ? 0 : (float)fmod(foc ? now - ED.restAt : now + (bg ? 0 : 2.6), 5.2), kp = sstep(0.5f, 1.1f, p) * (1 - sstep(4.4f, 5.0f, p));
  float z = 1.03f + kp * (0.07f + 0.04f * sinf((float)now * 1.3f)), pan = kp * 0.03f * sinf((float)now * 0.9f); /* (playing: the picture drifts) */
  float mx = X + 8, my = Y + 8, mw = t->w - 16, mh = t->h - 16; uint32_t pg = PAGE & 0x00ffffffu;
  #define MX(px, pw) (rtl ? mx + mw - (px) - (pw) : mx + (px))
  #define WA(v) WHITE_A((int)((v) * a))
  #define GREY(v) RGBA((int)(v), (int)(v), (int)(v), (int)(255 * a))
  gfx_clip_push(mx, my, mw, mh);
  if (bg) { /* the picture behind the whole page; its words, a row of cards over its foot */
    st_mini_art(bt, asp, mx, my, mw, mh, 10, z, pan, GREY(112 + 143 * kp));
    gfx_rrect_v(mx, my + mh * 0.4f, mw, mh * 0.6f, 10, pg, pg | ((uint32_t)(215 * a) << 24));
    gfx_rrect(MX(10, 46), my + 14, 46, 6, 3, WA(235 - 150 * kp)); gfx_rrect(MX(10, 30), my + 26, 30, 4, 2, WA(150 - 100 * kp));
    for (int q = 0; q < 5; q++) gfx_rrect(MX(10 + q * 30, 25), my + mh - 10 - 16, 25, 16, 3, WA(q ? 105 : 235));
    st_mini_bars(MX(mw - 30, 13), my + 12, kp * a); }
  else if (uf) { /* Unfold: the unit, its picture playing beside its words; the row's cards after it, a compact row under it */
    gfx_rrect(mx, my, mw, mh, 10, col_alpha(LAY_FLAT | 0xff000000u, a)); gfx_alpha_tex(gfx_radial_tex(), MX(-40, 160), my - 50, 160, 120, col_alpha(lay_theme(b), 0.4f * a));
    float uw = 112, uh = 36, aw = 62, uy = my + 12; gfx_rrect(MX(8, uw), uy, uw, uh, 5, RGBA(34, 36, 46, (int)(255 * a)));
    gfx_clip_push(MX(8, aw), uy, aw, uh); st_mini_art(bt, asp, MX(8, aw + 5) , uy, aw + 5, uh, 5, z, pan, GREY(150 + 105 * kp)); gfx_clip_pop();
    gfx_rrect(MX(8 + aw + 8, 30), uy + 9, 30, 5, 2.5f, WA(235)); gfx_rrect(MX(8 + aw + 8, 22), uy + 19, 22, 3, 1.5f, WA(130)); gfx_rrect(MX(8 + aw + 8, 26), uy + 26, 26, 3, 1.5f, WA(130));
    gfx_ring_out(MX(8, uw), uy, uw, uh, 5, 1.5f, WA(255));
    for (int q = 0; q < 3; q++) gfx_rrect(MX(8 + uw + 5 + q * 20, 15), uy, 15, 22, 3, WA(60));
    for (int q = 0; q < 8; q++) gfx_rrect(MX(8 + q * 20, 15), uy + uh + 10, 15, 22, 3, WA(46));
    st_mini_bars(MX(8 + 6, 13), uy + 5, kp * a); }
  else { /* the page still; the focused poster grown into its 16:9 card, playing, the row making room */
    st_mini_art(bt, asp, mx, my, mw, mh, 10, 1.03f, 0, GREY(70));
    gfx_rrect_v(mx, my + mh * 0.3f, mw, mh * 0.7f, 10, pg, pg | ((uint32_t)(225 * a) << 24));
    gfx_rrect(MX(10, 40), my + 12, 40, 5, 2.5f, WA(215)); gfx_rrect(MX(10, 26), my + 22, 26, 3, 1.5f, WA(130));
    float ph = 42, pw = 28, cw = pw + (ph * 16 / 9 - pw) * ease_apply(EASE_EMPH, kp), py = my + mh - 8 - ph;
    st_mini_art(bt, asp, MX(10, cw), py, cw, ph, 4, z, pan, GREY(190 + 65 * kp)); gfx_ring_out(MX(10, cw), py, cw, ph, 4, 1.5f, WA(255));
    for (int q = 1; q < 5; q++) gfx_rrect(MX(10 + cw + 6 + (q - 1) * (pw + 6), pw), py, pw, ph, 4, WA(62));
    st_mini_bars(MX(10 + 6, 13), py + 5, kp * a); }
  if (foc && !t->off && (bgt_state() == BGT_WAIT || bgt_state() == BGT_LOAD)) { float sw = 46, q = (float)fmod(now * 0.9, 1), sx = -sw + (mw + sw) * q; gfx_rrect(mx + sx, my + mh - 3, sw, 3, 1.5f, WA(200)); } /* (the real one on its way) */
  gfx_clip_pop();
  #undef MX
  #undef WA
  #undef GREY
}
/* one choice of the card (X, Y: its place on the screen, already mirrored) */
static void st_item_draw(Board *b, int cat, const SItem *t, float X, float Y, int kept, int rtl, float a) {
  (void)b; int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float lx = rtl ? X + t->w - 28 : X + 28, ex = rtl ? X + 28 : X + t->w - 28; /* (lx: the words' start; ex: the far end) */
  uint32_t tc = WHITE_A((int)(240 * a));
  if (t->kind == IK_SW) { const uint32_t *rgb = settings_accent_rgb(t->ci); uint32_t c = rgb[0] | 0xff000000u; gfx_circle(X + 30, Y + 30, 30, col_alpha(c, a));
    if (kept) icon_draw("check", X + 30 - 15, Y + 30 - 15, 30, st_dark_on(rgb[0]) ? RGBA(20, 20, 28, (int)(230 * a)) : WHITE_A((int)(255 * a))); return; }
  if (t->kind == IK_TILE) { int uf = style_shown() == LY_UNFOLD; if (uf) kept = !strcmp(t->val, "card"); /* (Unfold: in its unit, whatever is kept for the other layouts) */
    gfx_rrect(X, Y, t->w, t->h, 18, WHITE_A((int)(16 * a))); gfx_ring(X, Y, t->w, t->h, 18, 1, WHITE_A((int)(26 * a)));
    st_mini(b, t, X, Y, uf, rtl, a);
    if (kept) { float kx = rtl ? X + 12 : X + t->w - 12 - 26; gfx_circle(kx + 13, Y + 12 + 13, 13, RGBA(12, 11, 17, (int)(200 * a))); icon_draw("check", kx + 3, Y + 12 + 3, 20, WHITE_A((int)(255 * a))); }
    text_draw_wrapped(T(t->lb), X + t->w / 2, Y + t->h + 10 + (30 - text_line_height(24)) / 2.0f, 196, 2, 24, kept ? 700 : 500, WHITE_A((int)((kept ? 240 : 190) * a)), 0, ALIGN_CENTER, 30); return; }
  if (t->kind == IK_ACT && t->act == A_RESET) { text_draw_wrapped(T(t->lb), X + t->w / 2, Y + t->h / 2 - t->nl * ROW_LH / 2 + (ROW_LH - text_line_height(26)) / 2.0f, t->room, t->nl, 26, 600, WHITE_A((int)(170 * a)), 0, ALIGN_CENTER, ROW_LH); return; } /* (Reset Home: a quiet line) */
  float rr = st_rad(t); gfx_rrect(X, Y, t->w, t->h, rr, WHITE_A((int)(14 * a))); gfx_ring(X, Y, t->w, t->h, rr, 1, WHITE_A((int)(24 * a)));
  uint32_t lc = t->kind == IK_ACT && t->act == A_DORESET ? RGBA(255, 150, 140, (int)(245 * a)) : tc;
  float ty = t->stack ? Y + 17 : Y + t->h / 2 - t->nl * ROW_LH / 2 + (ROW_LH - text_line_height(26)) / 2.0f, cy = t->stack ? Y + t->h - 32 : Y + t->h / 2; /* (a stepper's control under its word when they don't fit side by side) */
  text_draw_wrapped(T(t->lb), lx, ty, t->room, t->nl, 26, 500, lc, 0, al, ROW_LH);
  if (t->kind == IK_OPT) { if (kept) icon_draw("check", rtl ? ex : ex - 28, cy - 14, 28, tc); }
  else if (t->kind == IK_SWITCH) { float k = ED.swk.v, sw = 72, sh = 40, sx = rtl ? ex : ex - sw, sy = cy - sh / 2, kx = rtl ? sx + sw - 4 - 32 - (sw - 40) * k : sx + 4 + (sw - 40) * k;
    gfx_rrect(sx, sy, sw, sh, sh / 2, col_mix(WHITE_A((int)(46 * a)), WHITE_A((int)(235 * a)), k)); gfx_circle(kx + 16, sy + sh / 2, 16, col_mix(WHITE_A((int)(255 * a)), RGBA(22, 22, 30, (int)(255 * a)), k)); }
  else if (t->kind == IK_STEP && t->act == 0) { int lv = (int)(home_k() * 100 + 0.5f), mx = scale_max(); char sz[12]; snprintf(sz, sizeof sz, "%d%%", lv); /* Size: − 100% + (right to left: − on the right) */
    float d = rtl ? 1 : -1, px = rtl ? ex : ex - 28, vx = ex + d * (28 + 14 + 42), mxx = rtl ? ex + 28 + 14 + 84 + 14 : ex - 28 - 14 - 84 - 14 - 28, iy = cy - 14;
    icon_draw("plus", px, iy, 28, WHITE_A((int)((lv >= mx ? 70 : 240) * a))); icon_draw("minus", mxx, iy, 28, WHITE_A((int)((lv <= 40 ? 70 : 240) * a)));
    text_draw(sz, vx, cy - text_line_height(26) / 2.0f, 26, 700, tc, 0, 0, ALIGN_CENTER); }
  else if (t->kind == IK_STEP) { const char *v[10]; int n = settings_choices("bgTrailerVol", v, NULL, 10); const char *cur = store_get("bgTrailerVol", settings_look_default("bgTrailerVol")); int ci = 0; for (int i = 0; i < n; i++) if (!strcmp(v[i], cur)) ci = i; /* Volume: ten steps */
    float vw = text_width("100", 26, 700, 0), sw = n * 13 - 4, sx0 = rtl ? ex + vw + 12 : ex - vw - 12 - sw; text_draw(cur, ex, cy - text_line_height(26) / 2.0f, 26, 700, tc, 0, 0, rtl ? ALIGN_LEFT : ALIGN_RIGHT);
    for (int i = 0; i < n; i++) { float qx = rtl ? sx0 + (n - 1 - i) * 13 : sx0 + i * 13; gfx_rrect(qx, cy - 7, 9, 14, 3, WHITE_A((int)((i <= ci ? 235 : 60) * a))); } }
  else if (t->kind == IK_ACT && t->act == A_ARRANGE) { static unsigned ser = ~0u; static int sh, tot; if (ser != store_serial()) { ser = store_serial(); static HomeSlot hs[MAXROWS + 3]; int m = board_home_slots(hs, MAXROWS + 3); tot = m; sh = 0; for (int i = 0; i < m; i++) sh += !hs[i].hidden; } /* (how many show of all there are) */
    char c[24]; snprintf(c, sizeof c, "%d / %d", sh, tot); text_draw(c, ex, cy - text_line_height(24) / 2.0f, 24, 600, WHITE_A((int)(170 * a)), 0, 0, rtl ? ALIGN_LEFT : ALIGN_RIGHT); }
  (void)cat;
}
/* Spoilers: a real episode of a series on Home (the one Home is on, else one being watched or coming, else any), its still,
   "S1 E2 · its title" and two lines of its story, drawn as the title page draws one not watched yet: the still blurred
   (spoil_picture) for both blur levels, and for "Blur pictures and text" its words out of focus too (spoil_text) */
typedef struct { char sid[SB_ID], title[256], ov[1024], th[512]; int ok; } SampleEp;
static void st_sample_got(cJSON *m, void *ud) { (void)m; (void)ud; } /* (the details land in the meta cache: read from there) */
/* an episode of series id worth showing (a title, its story and its still), from its details if they are in (asked for
   otherwise); vid: the one to prefer (the one being watched) */
static int st_sample_of(const char *id, const char *vid, SampleEp *S) {
  static char asked[6][SB_ID]; static double askAt[6]; cJSON *m = sb_meta_cached("series", id);
  if (!m) { int k = -1; for (int i = 0; i < 6; i++) if (!strcmp(asked[i], id)) k = i; if (k < 0 || app_now() - askAt[k] > 8) { static int rr; if (k < 0) { k = rr; rr = (rr + 1) % 6; } snprintf(asked[k], sizeof asked[k], "%s", id); askAt[k] = app_now(); sb_meta("series", id, st_sample_got, NULL); } return 0; }
  const cJSON *vs = js_arr(m, "videos"), *v, *best = NULL; int bs = -1;
  cJSON_ArrayForEach(v, vs) { int se = (int)js_num(v, "season", 0); if (se < 1) continue; const char *nm = js_str(v, "name", js_str(v, "title", "")), *ov = js_str(v, "overview", js_str(v, "description", "")), *th = js_str(v, "thumbnail", "");
    int sc = (*nm && strncasecmp(nm, "Episode", 7) ? 2 : 0) + (strlen(ov) > 40 ? 4 : 0) + (*th ? 4 : 0) + (vid && *vid && !strcmp(js_str(v, "id", ""), vid) ? 1 : 0); if (sc > bs) { bs = sc; best = v; } if (sc >= 11) break; }
  if (!best || bs < 10) return 0; /* (one with its own title, story and still) */
  char tag[32] = ""; int se = (int)js_num(best, "season", 0), ep = (int)js_num(best, "episode", js_num(best, "number", 0)); if (ep > 0) snprintf(tag, sizeof tag, "S%d E%d  \xc2\xb7  ", se, ep);
  snprintf(S->title, sizeof S->title, "%s%s", tag, js_str(best, "name", js_str(best, "title", ""))); snprintf(S->ov, sizeof S->ov, "%s", js_str(best, "overview", js_str(best, "description", ""))); snprintf(S->th, sizeof S->th, "%s", js_str(best, "thumbnail", ""));
  snprintf(S->sid, sizeof S->sid, "%s", id); S->ok = 1; fprintf(stderr, "[home] studio: the spoiler sample is %s %s\n", id, tag); return 1; }
static const SampleEp *st_sample(Board *b) {
  static SampleEp S; static double tryAt; const Item *f = focused_of(b);
  if (S.ok && (!f || strcmp(f->type, "series") || !strcmp(f->id, S.sid))) return &S; /* (kept until Home is on another series) */
  if (app_now() - tryAt < 0.25) return &S; tryAt = app_now();
  const Item *c[8]; int n = 0; if (f && !strcmp(f->type, "series")) c[n++] = f; /* the one Home is on, then those watched or coming, then any */
  for (int pass = 0; pass < 2 && n < 8; pass++) for (int i = 0; i < b->n && n < 8; i++) { const Row *r = &b->rows[i]; if (r->hidden || r->shelved) continue;
    for (int j = 0; j < r->items.n && n < 8; j++) { const Item *it = &r->items.items[j]; if (strcmp(it->type, "series") || (!pass && !(it->cw || it->airAt > 0)) || (pass && (it->cw || it->airAt > 0))) continue; int dup = 0; for (int q = 0; q < n; q++) dup |= !strcmp(c[q]->id, it->id); if (!dup) c[n++] = it; } }
  SampleEp t; memset(&t, 0, sizeof t); for (int i = 0; i < n; i++) if (st_sample_of(c[i]->id, c[i]->videoId, &t)) { S = t; break; }
  return &S; }
static void st_spoil_sample(Board *b, float X, float Y, int rtl, float a) {
  const SampleEp *e = st_sample(b); const Item *it = focused_of(b); char bu[512] = ""; int m = spoil_mode(); float w = 380, h = 214;
  const char *src = e->ok ? e->th : it ? sb_bg_mid(it, bu, sizeof bu) : "", *tt = e->ok ? e->title : it ? it->name : "", *ov = e->ok ? e->ov : b->heroSet ? b->view.desc : "";
  /* each choice eased in, never cut: the picture's blur and the words' blur fade over 0.3 s */
  static float kp = -1, kw = -1; static double at; double now = app_now(); float dt = (float)(now - at); at = now; if (dt < 0 || dt > 0.1f) dt = 0.1f;
  int bl = src[0] && spoil_blurable(src); float tp = m && bl ? 1.0f : 0.0f, tw = m == 2 ? 1.0f : 0.0f; if (kp < 0 || a < 0.01f) { kp = tp; kw = tw; }
  float st = dt / 0.3f; kp += clampf(tp - kp, -st, st); kw += clampf(tw - kw, -st, st); float ep = ease_apply(EASE_IN_OUT, kp), ew = ease_apply(EASE_IN_OUT, kw);
  gfx_opacity_push(a); gfx_rrect(X, Y, w, h, 18, WHITE_A(18));
  if (src[0] && ep < 0.999f) { GLuint t = img_get_shaped(src, (int)w, (int)h, 18, 1); if (t) gfx_image(t, X, Y, w, h, 18, WHITE_A(255), 0, 0, 1, 1); }
  if (bl && ep > 0.001f) { gfx_opacity_push(ep); spoil_picture(src, X, Y, w, h, 18); spoil_mark(X + w / 2, Y + h / 2 - 6, 64, 0, 0); gfx_opacity_pop(); }
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float tx = rtl ? X + w : X, ty = Y + h + 14; int n1, n2; const char *t1 = desc_fit_w(tt, w, 1, 26, 700, &n1), *t2 = desc_fit(ov, w, 2, 24, &n2);
  if (ew > 0.001f) { gfx_opacity_push(ew); spoil_text(t1, tx, ty, w, 1, 26, 700, WHITE_A(240), al, 0); spoil_text(t2, tx, ty + 40, w, 2, 24, 400, WHITE_A(200), al, 32); gfx_opacity_pop(); } /* (its words out of focus, as the title page draws them) */
  if (ew < 0.999f) { gfx_opacity_push(1 - ew); text_draw_wrapped(t1, tx, ty, w, 1, 26, 700, WHITE_A(240), 0, al, 0); text_draw_wrapped(t2, tx, ty + 40, w, 2, 24, 400, WHITE_A(180), 0, al, 32); gfx_opacity_pop(); }
  gfx_opacity_pop(); }
/* Colour: where "From the logo" and "From the artwork" take their colour from, for the title Home is on: its logo and its
   poster, each with the four colours the accent makes of it (accent_tints: the app's own derivation), the one focused or
   kept lit */
static void st_colour_src(Board *b, float X, float Y, int rtl, float a, int live) {
  const Item *it = focused_of(b); char pu[512] = "", lu[512] = ""; uint32_t cv[4], lg[4]; int own = 0, ok = 0;
  if (it) { sb_poster_of(it, pu, sizeof pu); sb_logo_of(it, lu, sizeof lu); ok = accent_tints(it->id, pu, lu, cv, lg, &own); }
  int lit = -1; if (live && ED.inCard && ED.sel < 2 && SL.cat == C_COLOUR && !SL.confirm) lit = ED.sel; else { const char *k = st_kept(C_COLOUR); lit = !strcmp(k, "logo") ? 0 : !strcmp(k, "adaptive") ? 1 : -1; }
  static Tween lk[2]; for (int q = 0; q < 2; q++) { tween_to(&lk[q], q == lit ? 1 : 0, 0.2f, EASE_SNAP); tween_tick(&lk[q], app_dt()); }
  gfx_opacity_push(a); gfx_rrect(X, Y, 380, 128, 18, WHITE_A(10)); gfx_ring(X, Y, 380, 128, 18, 1, WHITE_A(22));
  for (int q = 0; q < 2; q++) { float hx = rtl ? X + 190 - q * 190 : X + q * 190, l = live ? lk[q].v : (q == lit); gfx_rrect(hx + 5, Y + 5, 180, 118, 14, WHITE_A((int)(8 + 14 * l))); if (l > 0.01f) gfx_ring(hx + 5, Y + 5, 180, 118, 14, 1.5f, WHITE_A((int)(110 * l)));
    float pcx = hx + 95, pcy = Y + 46;
    if (q == 0) { float lw, lh; GLuint lt; if (lu[0] && !img_failed(lu) && logo_fit(lu, 156, 62, &lw, &lh, &lt)) gfx_image(lt, pcx - lw / 2, pcy - lh / 2, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1);
      else if (it) { int n; const char *nm = desc_fit_w(it->name, 160, 1, 22, 800, &n); text_draw(nm, pcx, pcy - text_line_height(22) / 2.0f, 22, 800, WHITE_A(235), -0.3f, 0, ALIGN_CENTER); } }
    else { GLuint pt = pu[0] ? img_get_shaped(pu, 42, 63, 7, 0) : 0; if (pt) gfx_image(pt, pcx - 21, pcy - 31.5f, 42, 63, 7, WHITE_A(255), 0, 0, 1, 1); else gfx_rrect(pcx - 21, pcy - 31.5f, 42, 63, 7, WHITE_A(30)); }
    const uint32_t *c = q == 0 ? lg : cv; for (int i = 0; i < 4; i++) { float sx = pcx - 39 + 26 * (rtl ? 3 - i : i); gfx_circle(sx, Y + 102, 9, ok ? c[i] | 0xff000000u : WHITE_A(40)); } }
  gfx_opacity_pop(); (void)own; }
/* a card's whole content (live: the one shown now, with the focus light; else the one fading out) */
static void st_content(Board *b, const SLay *L, float cx, float Y, float a, int live) {
  if (a <= 0.003f) return; int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, cat = L->cat; float ax = rtl ? cx + 380 : cx;
  text_draw_wrapped(L->confirm ? T("Reset everything?") : T(CAT_NAME[cat]), ax, Y + 62 - BL(32), 380, L->tl, 32, 600, WHITE_A((int)(250 * a)), 0, al, 40);
  if (L->confirm || cat == C_APPLY) text_draw_wrapped(T(L->confirm ? RESET_BODY : APPLY_BODY), ax, Y + L->bodyY, 380, L->bl, 24, 400, WHITE_A((int)(200 * a)), 0, al, 32);
  if (!L->confirm && cat == C_TRAILERS) { int off = L->n > 1 && L->it[1].off; text_draw_wrapped(T("Where"), ax, Y + L->whereY, 380, L->wl, 24, 500, WHITE_A((int)((off ? 60 : 170) * a)), 0, al, 30);
    if (L->ntl) text_draw_wrapped(T("No trailer for this title"), ax, Y + L->ntY, 380, L->ntl, 24, 500, WHITE_A((int)(150 * a)), 0, al, 30); } /* (it still saves) */
  const char *kv = CAT_KEY[cat] ? st_kept(cat) : "";
  for (int i = 0; i < L->n; i++) { const SItem *t = &L->it[i]; if (t->kind == IK_SW) continue; float ia = a * (t->off ? 0.35f : 1); st_item_draw(b, cat, t, rtl ? cx + 380 - t->x - t->w : cx + t->x, Y + t->y, t->val && !strcmp(t->val, kv), rtl, ia); }
  if (live && ED.inK.v > 0.003f) { float fk = ED.inK.v, fX = rtl ? cx + 380 - ED.fx.v - ED.fw.v : cx + ED.fx.v, fY = Y + ED.fy.v; /* the focus: a white light (never the accent), its fill under the words */
    gfx_opacity_push(fk * a); if (ED.ff.v > 0.01f) gfx_rrect(fX, fY, ED.fw.v, ED.fh.v, ED.fr.v, WHITE_A((int)(48 * ED.ff.v))); gfx_ring(fX, fY, ED.fw.v, ED.fh.v, ED.fr.v, 2.5f, WHITE_A(255)); gfx_opacity_pop(); }
  for (int i = 0; i < L->n; i++) { const SItem *t = &L->it[i]; if (t->kind != IK_SW) continue; st_item_draw(b, cat, t, rtl ? cx + 380 - t->x - t->w : cx + t->x, Y + t->y, t->val && !strcmp(t->val, kv), rtl, a); }
  if (!L->confirm && cat == C_COLOUR) { st_colour_src(b, cx, Y + L->srcY, rtl, a, live);
    const char *nm = NULL; if (live && ED.inCard && ED.sel < L->n && L->it[ED.sel].kind == IK_SW) nm = L->it[ED.sel].lb; else for (int i = 0; i < L->n; i++) if (L->it[i].kind == IK_SW && !strcmp(L->it[i].val, kv)) nm = L->it[i].lb; /* the colour's name: the one focused, else the one kept */
    if (nm) text_draw(T(nm), ax, Y + L->nameY, 24, 500, WHITE_A((int)(170 * a)), 0, 380, al); }
  if (!L->confirm && cat == C_SPOILERS) st_spoil_sample(b, cx, Y + L->sampleY, rtl, a); }
/* the card: its glass as tall as its content, the content crossfading (and sliding 10 px the way the rail moved) when the
   category changes, while the height and place glide */
static void st_card_draw(Board *b, float vis, float slide) {
  float X = MXR(ST_CX, ST_CW) + slide + nudge_x(&b->nudge) * 0.5f, Y = ED.cy.v + nudge_y(&b->nudge) * 0.5f, H = ED.ch.v, cx = X + ST_IN, k = ED.cf.v;
  st_glass(X, Y, ST_CW, H, 36, vis, 5); if (vis <= 0.003f) return;
  gfx_clip_push(X, Y, ST_CW, H);
  if (k < 0.999f) { float oa = vis * (1 - sstep(0, 0.6f, k)); if (oa > 0.003f) { gfx_offset_push(0, -10 * ED.cdir * k); st_content(b, &SLo, cx, Y, oa, 0); gfx_offset_pop(); } }
  float na = vis * (k < 0.999f ? sstep(0.25f, 1, k) : 1); if (na > 0.003f) { float dy = 10 * ED.cdir * (1 - k); if (dy != 0) gfx_offset_push(0, dy); st_content(b, &SL, cx, Y, na, 1); if (dy != 0) gfx_offset_pop(); }
  gfx_clip_pop(); }
/* the rail: a stop per category (the last, Apply), the lit disc gliding between them, each icon brightening as it nears */
static void st_rail_draw(Board *b, float vis, float slide) {
  int c[NCATS], n = st_cats(c); float H = st_rail_h(), Y = 576 - H / 2, X = MXR(ST_RX, ST_RW) + slide, cx = X + ST_RW / 2;
  st_glass(X, Y, ST_RW, H, 48, vis, 4); if (vis <= 0.003f) return; gfx_opacity_push(vis);
  { float dy = st_stop_y(ED.ry.v), in = ED.inK.v; gfx_circle(cx, dy, 36, WHITE_A((int)(66 - 30 * in))); if (in < 0.997f) gfx_ring(cx - 36, dy - 36, 72, 72, 36, 2.5f, WHITE_A((int)(255 * (1 - in)))); } /* (focused: 26 % and a white edge; open with the focus in the card: 14 %) */
  for (int i = 0; i < n; i++) { float sy = st_stop_y((float)i), e = 1 - fabsf((float)i - ED.ry.v); e = e < 0 ? 0 : e; icon_draw(CAT_ICON[c[i]], cx - 15, sy - 15, 30, WHITE_A((int)(153 + 102 * e))); }
  gfx_opacity_pop(); (void)b; }
/* Arrange rows: the hint's keys */
static float st_hint_w(int k2, const char *lb) { return 38 * 24 / 22.0f + (k2 ? 38 * 24 / 22.0f + 6 : 0) + 11 + text_width(lb, 24, 600, 0); }
static void st_hint(float x, float y, int k, int k2, const char *lb) { float s = 24 / 22.0f; if (k2) { key_hint_s(x, y, k, "", WHITE_A(235), 0, s); x += 38 * s + 6; } key_hint_s(x, y, k2 ? k2 : k, lb, WHITE_A(235), 0, s); }
static void arr_draw(Board *b, float ak) {
  int rtl = app_rtl();
  /* the hint: the three keys that do something here, now */
  { int kE = rtl ? K_LEFT : K_RIGHT; int k1[3], k2[3]; const char *lb[3]; int eh = ED.nsl && ED.sl[ED.ai < ED.nsl ? ED.ai : 0].hidden;
    if (ED.picked) { k1[0] = K_UP; k2[0] = K_DOWN; lb[0] = T("Move"); k1[1] = K_OK; k2[1] = 0; lb[1] = T("Drop"); k1[2] = K_BACK; k2[2] = 0; lb[2] = T("Cancel"); }
    else { k1[0] = K_OK; k2[0] = 0; lb[0] = T("Move"); k1[1] = kE; k2[1] = 0; lb[1] = eh ? T("Show") : T("Hide"); k1[2] = K_BACK; k2[2] = 0; lb[2] = T("Done"); }
    float w[3], tot = 0; for (int i = 0; i < 3; i++) { w[i] = st_hint_w(k2[i], lb[i]); tot += w[i]; } float gap = 56, cw = fmaxf(700, tot + 2 * gap + 80), hx = 960 - cw / 2, hy = 950;
    gfx_opacity_push(ak); gfx_rrect(hx, hy, cw, 64, 32, RGBA(18, 19, 25, 238)); gfx_ring(hx, hy, cw, 64, 32, 1, WHITE_A(30));
    float x = 960 - (tot + 2 * gap) / 2; for (int i = 0; i < 3; i++) { int ii = rtl ? 2 - i : i; st_hint(x, hy + 32, k1[ii], k2[ii], lb[ii]); x += w[ii] + gap; }
    gfx_opacity_pop(); } }
static void studio_draw(Board *b) {
  float rk = ED.rk.v, ak = ED.ak.v, vis = rk * (1 - ak); int rtl = app_rtl();
  if (vis > 0.003f) { float slide = (1 - rk) * 40 * (rtl ? -1 : 1); /* in from the edge */
    uint32_t pg = PAGE & 0x00ffffffu, g = pg | ((uint32_t)(0.62f * 255 * vis) << 24); if (rtl) gfx_rrect_h(0, 0, 760, SB_H, 0, g, pg); else gfx_rrect_h(1160, 0, 760, SB_H, 0, pg, g); /* the legibility strip: the one gradient */
    st_rail_draw(b, vis, slide); st_card_draw(b, vis, slide); }
  if (ak > 0.003f) arr_draw(b, ak); }
/* development: SB_STUDIO_FIT=1: every word of the Appearance studio in every language measured against the box it is
   drawn in, through the same layout the studio draws (st_layout): the cards' titles and rows (a row may take two lines, a
   stepper its control under its word), the tiles' words, "Where", the no-trailer line, the reset's and Apply's words, the
   colours' names, the card's height, the top bar's capsule and Arrange rows' names and keys. Nothing may be cut, end in an
   ellipsis or have a word wider than its line. Prints each that does not fit, then the count; SB_STUDIO_FIT=all prints
   every measure */
static int fit_lines(const char *s, float room, int maxL, int px, int wt) { return st_word_fits(s, room, px, wt) && text_wrap_count(s, room, maxL + 1, px, wt, 0) <= maxL; }
int studio_fit_check(const char *assetDir) {
  int bad = 0, n = i18n_lang_count(), all = getenv("SB_STUDIO_FIT") && !strcmp(getenv("SB_STUDIO_FIT"), "all");
  #define FAIL(...) do { bad++; fprintf(stderr, "[fit] %s: ", lc); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
  for (int i = -1; i < n; i++) { const char *lc = i < 0 ? "en" : i18n_lang_code(i); if (i >= 0 && !strcmp(lc, "en")) continue; i18n_init(assetDir, lc); float tallest = 0; const char *tallCat = "";
    for (int cat = 0; cat <= NCATS; cat++) { int conf = cat == NCATS; SLay L; st_layout(&L, conf ? C_LAYOUT : cat, conf); const char *ttl = conf ? T("Reset everything?") : T(CAT_NAME[cat]);
      if (!fit_lines(ttl, ST_W, 2, 32, 600)) FAIL("the title \"%s\" does not fit in two lines", ttl);
      if (L.h > tallest) { tallest = L.h; tallCat = ttl; }
      if (L.h > 1040 - 110) FAIL("the card \"%s\" is %.0f tall (%.0f at most)", ttl, L.h, 1040.0f - 110);
      for (int k = 0; k < L.n; k++) { const SItem *t = &L.it[k]; if (!t->lb || t->kind == IK_SW) continue; const char *s = T(t->lb);
        if (t->kind == IK_TILE) { if (!fit_lines(s, 196, 2, 24, 700)) FAIL("the tile \"%s\" does not fit under its tile", s); continue; }
        int wt = t->kind == IK_ACT && t->act == A_RESET ? 600 : 500;
        if (all) fprintf(stderr, "[fit] %s: \"%s\" %.0f of %.0f px (%d line%s%s)\n", lc, s, text_width(s, 26, wt, 0), t->room, t->nl, t->nl > 1 ? "s" : "", t->stack ? ", its control under it" : "");
        if (t->stack ? text_width(s, 26, wt, 0) > t->room : !fit_lines(s, t->room, t->nl, 26, wt)) FAIL("\"%s\" does not fit its row (%.0f px of room, %d line%s)", s, t->room, t->nl, t->nl > 1 ? "s" : ""); }
      if (!conf && cat == C_TRAILERS) { if (!fit_lines(T("Where"), ST_W, 2, 24, 500)) FAIL("\"%s\"", T("Where")); if (!fit_lines(T("No trailer for this title"), ST_W, 2, 24, 500)) FAIL("\"%s\" does not fit in two lines", T("No trailer for this title")); }
      if (conf && !fit_lines(T(RESET_BODY), ST_W, 8, 24, 400)) FAIL("the reset's words do not fit");
      if (!conf && cat == C_APPLY && !fit_lines(T(APPLY_BODY), ST_W, 4, 24, 400)) FAIL("Apply's words do not fit in four lines");
      if (!conf && cat == C_COLOUR) for (int k = 0; k < L.n; k++) if (L.it[k].kind == IK_SW && text_width(T(L.it[k].lb), 24, 500, 0) > ST_W) FAIL("the colour \"%s\" is wider than its line", T(L.it[k].lb)); }
    if (all) fprintf(stderr, "[fit] %s: the tallest card \"%s\" %.0f\n", lc, tallCat, tallest);
    { const char *cl[2] = { T("Home Studio"), T("Arrange rows") }; for (int k = 0; k < 2; k++) if (text_width(cl[k], 32, 700, 0) + 112 > 1400) FAIL("the capsule's \"%s\" is too wide", cl[k]); }
    { const char *rn[3] = { T("Continue Watching"), T("Upcoming episodes"), T("Live TV") }; for (int k = 0; k < 3; k++) if (!fit_lines(rn[k], ARR_NAME_W, 2, 30, 600)) FAIL("Arrange rows: \"%s\" does not fit its strip", rn[k]); if (text_width(T("Hidden"), 24, 500, 0) > ARR_NAME_W) FAIL("\"%s\"", T("Hidden")); }
    { const char *hl[8] = { T("Move"), T("Drop"), T("Cancel"), T("Show"), T("Hide"), T("Back"), T("Done"), T("Show / hide") }; float tot = 0; for (int k = 0; k < 8; k++) { float w = st_hint_w(0, hl[k]); if (w > tot) tot = w; } if (3 * tot + 2 * 56 + 80 > 1800) FAIL("Arrange rows' keys are too wide (%.0f)", 3 * tot + 2 * 56 + 80); } }
  #undef FAIL
  fprintf(stderr, "[fit] studio: %d word%s do not fit\n", bad, bad == 1 ? "" : "s"); return bad; }

/* ---- the demo: Settings' big picture of it (Settings > Home Studio), the studio itself playing on its own over Home ----
   Home's page as it was left, drawn into a picture again every 1.5 s, and the rail and card over it going down their
   stops (4.4 s each), stepping into the card and over a few of its choices: drawn into a 960 x 540 picture shown in the
   page. Its state is a copy of the studio's own, swapped in for each frame: Home and the studio are never touched, and
   no choice is previewed */
static GfxTarget hdHome, hdT, hdGl[3], hdAlt; static int hdBroken, hdOn, hdSel0, hdLast, hdHomeN, hdAltSt = -1, hdAltN, hdBase = -2; static double hdT0, hdHomeAt, hdAltAt; static Tween hdDip; static __typeof__(ED) hdED; static SLay hdSL, hdSLo;
void homeedit_demo_free(void) { for (int i = 0; i < 3; i++) if (hdGl[i].fbo) gfx_target_free(&hdGl[i]); if (hdHome.fbo) gfx_target_free(&hdHome); if (hdT.fbo) gfx_target_free(&hdT); if (hdAlt.fbo) gfx_target_free(&hdAlt); hdOn = 0; hdHomeAt = 0; hdHomeN = 0; hdAltSt = -1; hdAltN = 0; hdBase = -2; }
static void hd_backdrop_of(const Item *it);
static void hd_backdrop(Board *b) { hd_backdrop_of(focused_of(b)); }
static void hd_backdrop_of(const Item *it) { /* Home's picture behind its rows (Classic: the focused title's, as the app's backdrop shows it) */
  char bu[512]; float asp = 0; GLuint t = it && sb_bg_mid(it, bu, sizeof bu)[0] ? img_get(bu, 1280, 720, &asp) : 0;
  if (t && asp > 0) { float u0, v0, u1, v1; img_cover_uv(asp, SB_W / SB_H, 0, &u0, &v0, &u1, &v1); gfx_image(t, 0, 0, SB_W, SB_H, 0, WHITE_A(255), u0, v0, u1, v1); }
  gfx_rrect_h(0, 0, SB_W * 0.7f, SB_H, 0, RGBA(12, 11, 17, 235), RGBA(12, 11, 17, 0)); gfx_rrect_v(0, SB_H * 0.45f, SB_W, SB_H * 0.55f, 0, RGBA(12, 11, 17, 0), RGBA(12, 11, 17, 240)); }
/* Home's page in layout st, drawn into t, the real Home put back at once (it is not on screen under Settings): the
   demo's Layout card shows each choice it steps over, as the studio itself does on Home */
static void hd_snap(Board *b, int st) { hsShown = st; tween_set(&hsA, 1); LS.snap = 1; LS.ciRow = LS.ufRow = -1; for (int i = 0; i < b->n; i++) { b->rows[i].ukSet = 0; slide_row(&b->rows[i]); tween_set(&b->rows[i].off, b->rows[i].off.to); } lay_tick(b, 0); } /* (lay_tick: the layout's own places, Cinema's hero row, Unfold's stage and open card, set at once) */
static void hd_home_as(Board *b, int st, GfxTarget *t) {
  int was = hsShown; hsForce = st; hd_snap(b, st); int hn = hit_count();
  gfx_target_begin(t, PAGE | 0xff000000u); hd_backdrop(b); board_page(b); gfx_target_end(); hit_trim(hn);
  hsForce = -1; hd_snap(b, was >= 0 ? was : home_style()); }
static void hd_capsule(void) { /* what it is, at the top, as the top bar's capsule says it */
  const char *s2 = T(home_rows_only() ? "Arrange rows" : "Home Studio"); float tw = text_width(s2, 26, 700, 0), w = 28 + 30 + 14 + tw + 30, h = 60, x = SB_W / 2 - w / 2, y = 20; int rtl = app_rtl(); /* (where the top bar's capsule says it) */
  st_glass(x, y, w, h, h / 2, 1, 3); icon_draw("pf_edit", rtl ? x + w - 28 - 30 : x + 28, y + 15, 30, WHITE_A(235)); text_draw(s2, rtl ? x + 30 : x + 28 + 30 + 14, y + h / 2 - text_line_height(26) / 2.0f, 26, 700, WHITE_A(245), 0, 0, ALIGN_LEFT); }
int homeedit_demo_draw(float x, float y, float w, float h, float r, float a) {
  Board *b = &boards[0]; if (b->n <= 0 || ED.on || !home_edit_available() || first_visible_row(b, 0, 1) < 0) return 0; /* (rows to show: a Home marked to be made again (board_invalidate, any setting changed) still has them) */
  if (!hdT.fbo && (hdBroken || !gfx_target_create(&hdT, 960, 540) || !gfx_target_create(&hdHome, 960, 540) || !gfx_target_create(&hdGl[0], 480, 270) || !gfx_target_create(&hdGl[1], 240, 135) || !gfx_target_create(&hdGl[2], 240, 135))) { hdBroken = 1; homeedit_demo_free(); return 0; }
  double now = app_now(), dt = app_dt();
  if (!hdHomeAt || (hdHomeN < 5 && now - hdHomeAt > 1.5)) { hdHomeAt = now; hdHomeN++; int hn = hit_count(); /* Home's page, and its blurred copy for the glass: again while its pictures may still be coming (5 times, 1.5 s apart), then kept (Home does not change under Settings; a slow frame each time on a TV) */
    gfx_target_begin(&hdHome, PAGE | 0xff000000u); hd_backdrop(b); board_page(b); gfx_target_end(); hit_trim(hn);
    gfx_target_begin(&hdGl[0], PAGE); gfx_image(hdHome.tex, 0, 0, SB_W, SB_H, 0, WHITE_A(255), 0, 1, 1, 0); gfx_rect(0, 0, SB_W, SB_H, BLACK_A(46)); gfx_target_end();
    gfx_target_begin(&hdGl[1], PAGE); gfx_image(hdGl[0].tex, 0, 0, SB_W, SB_H, 0, WHITE_A(255), 0, 1, 1, 0); gfx_target_end();
    gfx_blur_pass(&hdGl[2], hdGl[1].tex, 240, 135, 0, 1.0f); gfx_blur_pass(&hdGl[1], hdGl[2].tex, 240, 135, 1, 1.0f);
    if (hdHomeN <= 2 && (hdAlt.fbo || gfx_target_create(&hdAlt, 960, 540))) { static const int L[3] = { 0, 1, 3 }; for (int i = 0; i < 3; i++) if (L[i] != style_shown()) hd_home_as(b, L[i], &hdAlt); hdAltSt = -1; } } /* (the other layouts drawn once, unseen: their pictures asked for, ready when the Layout card shows them) */
  /* the studio's state swapped for the demo's */
  __typeof__(ED) keep = ED; SLay kSL = SL, kSLo = SLo; int kLast = lastCat;
  int c[NCATS], nc = st_cats(c); if (nc > 1) nc--; /* (Apply left out: nothing to show) */
  if (!hdOn) { hdOn = 1; hdT0 = now; memset(&ED, 0, sizeof ED); ED.cat = c[0]; SLo.n = 0; st_build(); tween_set(&ED.ry, 0); tween_set(&ED.cf, 1); tween_set(&ED.ch, SL.h); tween_set(&ED.cy, st_card_y(ED.cat, SL.h)); tween_set(&ED.rk, 1); }
  else { ED = hdED; SL = hdSL; SLo = hdSLo; }
  double el = now - hdT0, ph = fmod(el, 4.4); int ci = c[(int)(el / 4.4) % (nc > 0 ? nc : 1)];
  if (ci != ED.cat) { ED.inCard = 0; st_set_cat(ci); }
  st_build(); int in = ph >= 0.9 && ph < 3.9;
  if (in && !ED.inCard && SL.n) { st_enter_card(); hdSel0 = ED.sel; hdLast = -1; } else if (!in && ED.inCard) ED.inCard = 0;
  if (ED.inCard) { int steps = (int)((ph - 0.9) / 0.75); if (steps != hdLast) { hdLast = steps; int i = hdSel0; for (int s2 = 0; s2 < steps; s2++) { int j = st_find(i, app_rtl() ? K_LEFT : K_RIGHT); if (j < 0) j = st_find(i, K_DOWN); if (j < 0) j = st_first(); i = j; } if (i >= 0 && i < SL.n) ED.sel = i; } }
  /* its motion, as edit_tick moves it (the top bar and the previews left alone) */
  tween_tick(&ED.ry, dt); tween_tick(&ED.cf, dt);
  { float yy = st_card_y(ED.cat, SL.h); if (ED.ch.to != SL.h) tween_to(&ED.ch, SL.h, 0.22f, EASE_SNAP); if (ED.cy.to != yy) tween_to(&ED.cy, yy, 0.22f, EASE_SNAP); tween_tick(&ED.ch, dt); tween_tick(&ED.cy, dt); }
  { float k = ED.inCard ? 1 : 0; tween_to(&ED.inK, k, 0.16f, EASE_SNAP); tween_tick(&ED.inK, dt); }
  if (ED.inCard && ED.sel < SL.n) { float fx, fy, fw, fh, fr, ff; st_focus_box(&SL.it[ED.sel], &fx, &fy, &fw, &fh, &fr, &ff); tween_to(&ED.fx, fx, 0.16f, EASE_SNAP); tween_to(&ED.fy, fy, 0.16f, EASE_SNAP); tween_to(&ED.fw, fw, 0.16f, EASE_SNAP); tween_to(&ED.fh, fh, 0.16f, EASE_SNAP); tween_to(&ED.fr, fr, 0.16f, EASE_SNAP); tween_to(&ED.ff, ff, 0.16f, EASE_SNAP); }
  tween_tick(&ED.fx, dt); tween_tick(&ED.fy, dt); tween_tick(&ED.fw, dt); tween_tick(&ED.fh, dt); tween_tick(&ED.fr, dt); tween_tick(&ED.ff, dt);
  { int on = strcmp(store_get("bgTrailer", "true"), "false") != 0; tween_to(&ED.swk, on ? 1 : 0, 0.16f, EASE_SNAP); tween_tick(&ED.swk, dt); }
  tween_set(&ED.rk, 1); tween_set(&ED.ak, 0);
  /* the Layout card: Home in the focused layout (drawn again a few times, 1 s apart, while its pictures come), the page
     dipping out and back in as it changes, as on Home */
  int lay = -1; if (ED.cat == C_LAYOUT && ED.inCard && ED.sel < SL.n && SL.it[ED.sel].val) { int v = atoi(SL.it[ED.sel].val); if (v != style_shown()) lay = v; }
  if (lay >= 0 && (hdAlt.fbo || gfx_target_create(&hdAlt, 960, 540)) && (hdAltSt != lay || (hdAltN < 4 && now - hdAltAt > 1.0))) { hdAltN = hdAltSt == lay ? hdAltN + 1 : 1; hdAltSt = lay; hdAltAt = now; hd_home_as(b, lay, &hdAlt); }
  int base = lay >= 0 && hdAlt.fbo ? lay : -1; if (base != hdBase && getenv("SB_HOMEDEMO_LOG")) fprintf(stderr, "[studio] demo: Home %s\n", base >= 0 ? (base == 1 ? "in Cinema" : base == 3 ? "in Unfold" : "in Classic") : "as it is"); /* (development) */
  if (base != hdBase) { if (hdBase != -2) { tween_set(&hdDip, 0); tween_to(&hdDip, 1, 0.2f, EASE_SNAP); } else tween_set(&hdDip, 1); hdBase = base; } tween_tick(&hdDip, dt);
  int hn = hit_count(); hdGlass = hdGl[1].tex;
  gfx_target_begin(&hdT, PAGE | 0xff000000u); gfx_image(base >= 0 ? hdAlt.tex : hdHome.tex, 0, 24 * (1 - hdDip.v), SB_W, SB_H, 0, WHITE_A((int)(255 * hdDip.v)), 0, 1, 1, 0); hd_capsule(); studio_draw(b); gfx_target_end();
  hdGlass = 0; hit_trim(hn);
  hdED = ED; hdSL = SL; hdSLo = SLo; ED = keep; SL = kSL; SLo = kSLo; lastCat = kLast;
  gfx_image(hdT.tex, x, y, w, h, r, WHITE_A((int)(255 * a)), 0, 1, 1, 0);
  return 1; }

/* ---- the guide's picture of Home (and of Discover), drawn here with Home's own pieces and sizes: its backdrop and
   shading, the Classic hero (the logo, the facts, the words, the Play / Resume pill), the rows' titles and cards, the
   focus' lift and the hold's line. The titles are the guide's own (they are there at a first start, whatever Home has
   loaded); nothing of the boards is read or changed ---- */
static const MetaParts *pic_meta(const Item *it, int px) { /* (two pictures crossfading: a few kept) */
  static MetaParts mp[4]; static char id[4][SB_ID]; static int pxs[4], next;
  for (int i = 0; i < 4; i++) if (pxs[i] == px && !strcmp(id[i], it->id) && !meta_stale(&mp[i])) return &mp[i];
  int i = next; next = (next + 1) % 4; snprintf(id[i], sizeof id[i], "%s", it->id); pxs[i] = px; meta_prep(&mp[i], it->metaLine, NULL, "", px); return &mp[i]; }
static float pic_card(const void *owner, int key, const Item *it, float x, float y, float w, float h, int wide, int focused, float hold, float *rect) {
  unsigned long long lk = lift_key(owner, key); lift_begin(lk, focused, focused ? hold : 0, x, y, w, h, CARD_R);
  card_draw_wh(it, x, y, w, h, wide, 0, 1);
  if (focused && hold > 0) hold_trace_draw(x, y, w, h, CARD_R, ease_apply(EASE_IN_OUT, hold));
  lift_end(lk, x, y, w, h, CARD_R);
  if (focused && rect) { rect[0] = x; rect[1] = y; rect[2] = w; rect[3] = h; } return w; }
static void pic_disc(BoardPic *p) { /* Discover: the spotlight over the picture, its dots and filters, the first lines of the grid */
  const Item *hi = p->hero; int rtl = app_rtl(); float cx = SB_W / 2;
  gfx_alpha_tex(scrim_tex(), 110, 96, SB_W - 220, 400, RGBA(12, 11, 17, 255));
  if (hi) { gfx_opacity_push(p->heroA);
    static float tw; static unsigned lg; if (lg != i18n_gen() || tw <= 0) { lg = i18n_gen(); tw = text_width(trending_up(), 25, 800, 5.0f); }
    float ly = TREND_Y + (text_line_height(22) - text_line_height(25)) / 2; text_draw(trending_up(), cx + 9, ly, 25, 800, WHITE_A(236), 5.0f, 0, ALIGN_CENTER);
    gfx_circle(rtl ? cx + 9 + tw / 2 + 16 : cx + 9 - tw / 2 - 16, ly + text_line_height(25) / 2, 5, acc_light() | 0xff000000u);
    char lu[512]; sb_logo_of(hi, lu, sizeof lu); int dl = hi->description[0] ? text_wrap_count(hi->description, 1500, 2, DD_PX, 400, 0) : 0;
    float metaH = text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34, textH = 16 + metaH + (dl ? 10 + dl * DD_LH : 0), top = TREND_Y + text_line_height(22) + 22, bot = ROWS_TOP - 30, avail = bot - top - textH;
    float lw = 0, lh = 0; GLuint lt = 0; int hasLogo = logo_fit_area(lu, 100000, 760, avail < 90 ? 90 : avail > 210 ? 210 : avail, &lw, &lh, &lt); float headH = hasLogo ? lh : 58 * 1.04f, y = top + (bot - top - headH - textH) / 2;
    if (hasLogo) gfx_image(lt, cx - lw / 2, y, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1); else text_draw(hi->name, cx, y, 58, 800, WHITE_A(255), -1.6f, 1700, ALIGN_CENTER);
    y += headH + 16; meta_draw_p(pic_meta(hi, META_PX), cx, y, WHITE_A(255), ALIGN_CENTER); y += metaH;
    if (dl) text_draw_wrapped(hi->description, cx, y + 10, 1500, 2, DD_PX, 400, WHITE_A(204), 0, ALIGN_CENTER, DD_LH);
    gfx_opacity_pop(); }
  { int n = 8; float x = SB_W / 2 - (n * 20 + 30 + n * 10) / 2.0f + 5, y = ROWS_TOP - 16; /* the dots: the current one wider and lit */
    for (int i = 0; i < n; i++) { float w = i ? 10 : 40, dx = rtl ? SB_W - x - w : x; gfx_rrect(dx, y, w, 10, 5, i ? WHITE_A(107) : acc_light() | 0xff000000u); x += w + 10; } }
  { const char *ch[2] = { T("All"), T("Popular") }; float ws[2], tot = 0, h = 56, y = ROWS_TOP + 24; for (int i = 0; i < 2; i++) { ws[i] = 26 + text_width(ch[i], 24, 700, 0) + 10 + 18 + 26; tot += ws[i] + (i ? 12 : 0); } /* the filter strip's pills, as filt_draw */
    float x = SB_W / 2 - tot / 2; for (int i = 0; i < 2; i++) { float bx = rtl ? SB_W - x - ws[i] : x; gfx_rrect(bx, y, ws[i], h, h / 2, WHITE_A(18)); gfx_ring(bx, y, ws[i], h, h / 2, 1, WHITE_A(36));
      text_draw(ch[i], rtl ? bx + ws[i] - 26 : bx + 26, y + h / 2 - text_line_height(24) / 2, 24, 700, WHITE_A(225), 0, 0, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
      chev_draw((rtl ? bx + 26 - 2 : bx + ws[i] - 26 - 18 + 2) + 9, y + h / 2, 0, rtl, WHITE_A(225)); x += ws[i] + 12; } }
  int cols = grid_cols(); float gx0 = (SB_W - (cols * (GC_W + RGAP) - RGAP)) / 2, gy = ROWS_TOP + FILT_H + 18;
  for (int r = 0; r < 2; r++) for (int c = 0; c < cols && p->nposters; c++) { int i = r * cols + c, f = p->row >= 0 && r == (int)p->row && c == p->col; float x = gx0 + c * (GC_W + RGAP); if (rtl) x = SB_W - x - GC_W;
    if (!f) pic_card(p->owner, 200 + i, &p->posters[i % p->nposters], x, gy + r * (GC_H + 52), GC_W, GC_H, 0, 0, 0, NULL); }
  if (p->row >= 0 && p->nposters) { int r = (int)p->row, c = p->col, i = r * cols + c; float x = gx0 + c * (GC_W + RGAP); if (rtl) x = SB_W - x - GC_W;
    pic_card(p->owner, 200 + i, &p->posters[i % p->nposters], x, gy + r * (GC_H + 52), GC_W, GC_H, 0, 1, p->hold, &p->fx); }
}
void board_picture(BoardPic *p) {
  const Item *hi = p->hero; p->fx = p->fy = p->fw = p->fh = 0;
  { char bu[512]; float asp = 0; GLuint t = hi && sb_bg_mid(hi, bu, sizeof bu)[0] ? img_get(bu, 1280, 720, &asp) : 0; bg_still(t, asp, 0); }
  if (p->disc) { pic_disc(p); return; }
  int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT; float x = rtl ? SB_W - HERO_X : HERO_X, y = HERO_Y + 14;
  int cwOn = p->ncw > 0 && p->row < 0.5f; const Item *fi = cwOn ? &p->cw[p->col % p->ncw] : p->nposters ? &p->posters[p->col % p->nposters] : NULL;
  /* the hero: the logo (the name when it has none), the facts, the words; the pill where OK plays, just over the rows */
  if (hi && p->heroA > 0.003f) { gfx_opacity_push(p->heroA);
    char lu[512]; sb_logo_of(hi, lu, sizeof lu); float lw, lh; GLuint lt;
    if (logo_fit(lu, 480, 150, &lw, &lh, &lt)) { gfx_image(lt, rtl ? x - lw : x, y, lw, lh, 0, WHITE_A(255), 0, 0, 1, 1); y += lh; }
    else y += text_draw_wrapped(hi->name, x, y, HERO_W, 2, 76, 800, WHITE_A(255), -1.6f, al, 76 * 1.04f) * 76 * 1.04f;
    float metaH = text_line_height(META_PX) > 34 ? text_line_height(META_PX) : 34; int pl = hi->cw || play_home_on(); float pTop = ROWS_TOP - 18 - play_h(26);
    y += 20; meta_draw_p(pic_meta(hi, META_PX), x, y, WHITE_A(255), al); y += metaH;
    y += 16; { int dn = (int)(((pl ? pTop - 12 : ROWS_TOP - 14) - y) / DESC_LH); if (dn > 3) dn = 3; if (dn > 0) text_draw_wrapped(hi->description, x, y, HERO_W, dn, DESC_PX, 400, WHITE_A(204), 0, al, DESC_LH); }
    if (pl) play_line_at(hi, x, pTop, 26, 1, al);
    gfx_opacity_pop(); }
  /* the rows: Continue Watching (wide), then the posters; the focused one at the rows' top, the one above gone */
  float lh = text_line_height(31), dy = 18 + lh + 26, cwH = p->ncw ? dy + RW_H + 34 : 0, k = p->ncw ? clampf(p->row, 0, 1) : 1, top = ROWS_TOP - cwH * k;
  gfx_clip_push(0, ROWS_TOP, SB_W, SB_H - ROWS_TOP);
  for (int r = 0; r < 2; r++) { int n = r ? p->nposters : p->ncw; if (!n) continue; const Item *items = r ? p->posters : p->cw; int wide = !r, act = r ? !cwOn : cwOn;
    float ra = r ? 1 : 1 - k, cw = wide ? RW_W : RC_W, ch = wide ? RW_H : RC_H, step = cw + RGAP, ry = r ? top + cwH : top, cy = ry + dy, off = act ? p->off : 0;
    if (ra > 0.003f) { gfx_opacity_push(ra);
      text_draw(r ? p->rowTitle : p->cwTitle, rtl ? SB_W - 52 : 52, ry + 18, 31, 700, RGB(0xe9, 0xe9, 0xee), -0.3f, SB_W - 104, al);
      for (int pass = 0; pass < 2; pass++) for (int i = 0; i < 8; i++) { float cx = 48 + i * step - off; if (cx > SB_W || cx + cw < 0) continue; if (rtl) cx = SB_W - cx - cw;
        int f = act && i == p->col; if (f != pass) continue; /* (the focused card last, over its neighbours as it grows) */
        pic_card(p->owner, r * 100 + i, &items[i % n], cx, cy, cw, ch, wide, f, p->hold, &p->fx); }
      gfx_opacity_pop(); } }
  gfx_clip_pop(); (void)fi;
}
