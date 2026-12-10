/* The Player studio (see pstudio.h). In the shape of the Appearance studio on Home (screens/board.c): the same rail (96
   wide, a stop every 92), the same card (440 wide, 20 from the rail, its words 30 inside), the same glass, focus light
   (white, never the accent, no glow), ticks, timings and easing. Two levels: the rail (Up / Down a stop, the card
   following; OK or toward the picture into the card; Back closes) and the card (Back, or toward the edge from its last
   column, back to the rail).
     A choice (a row with a tick, a swatch, a chip): the focus previews it on the frame, OK keeps it, leaving puts the
       kept one back.
     A stepper (Size, Position, Background, Brightness, Font) and a switch have no choice to rest on: each step, each
       flip is kept at once, as the Appearance studio's Size, Volume and On Home are and as the player's own style card is.
   Nothing of the player is drawn here: the frame's subtitles, bar, previews, card and pill are the player's own
   (screens/player.c player_studio_*, ui/prompts.c). The frame: a still (the last thing watched, else a title from Home,
   else the app's own demo picture), a touch darker; over a film, the film itself, paused. The Picture stop shows the
   three sizes on a film with cinema bars in its picture (the case they differ on): the still inside those bars, grown
   as apply_aspect grows it. Every word is measured in the language shown: a row whose words don't fit beside its control
   takes two lines or sets its control under them, a value too long for its place is drawn smaller; nothing is ever cut
   or ends in an ellipsis.
   The cost: the still is one picture the app already knows how to keep (1280 x 720), its glass is blurred once when it
   comes; a frame of the studio is the still, a dozen rows and the stop's preview, nothing made per frame. */
#include "screens/pstudio.h"
#include "screens/player.h"
#include "screens/settings.h"
#include "screens/board.h"
#include "core/store.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/hit.h"
#include "core/prevspike.h"
#include "core/tmdb.h"
#include "core/net.h"
#include "cJSON.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/img.h"
#include "ui/icon.h"
#include "ui/glass.h"
#include "ui/prompts.h"
#include "ui/sound.h"
#include "ui/subfonts.h"
#include "platform/plat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static int dmOn; /* the Settings demo has the studio's state (see the end of this file) */
enum { C_SUBS, C_SEEK, C_PICT, C_NEXT, C_SKIP, C_APPLY, NCATS };
static const char *const CAT_NAME[NCATS] = { "Subtitles", "Seek bar", "Picture size", "Next episode card", "Skip intro and recap", "Apply" };
static const char *const CAT_ICON[NCATS] = { "ps_subs", "ps_seek", "ps_picture", "ps_next", "ps_skip", "check" };
#define APPLY_BODY "Keep everything as it is now and close."
#define ST_RX 1776.0f  /* the rail (left to right; right to left it is mirrored): 96 wide, its stops 92 apart round y 576 */
#define ST_RW 96.0f
#define ST_CX 1316.0f  /* the card: 440 wide, 20 from the rail, its words 30 inside (380 wide) */
#define ST_CW 440.0f
#define ST_IN 30.0f
#define ST_W 380.0f
#define ROW_LH 30.0f
#define NSW 3          /* the switches a card can hold */
int pstudio_prev_can(void) { static int dev = -1; if (dev < 0) dev = getenv("SB_PSTUDIO_PREV") != NULL || getenv("SB_PSTUDIO_FIT") != NULL; return dev || prev_available(); } /* previews on the seek bar: only where this app can make them, as in Settings (development: SB_PSTUDIO_PREV=1 shows them on the Mac, which has no decoder) */
static float MXR(float x, float w) { return app_rtl() ? SB_W - x - w : x; }
static float st_rail_h(void) { return 92.0f * (NCATS - 1) + 96; }
static float st_stop_y(float i) { return 576 - st_rail_h() / 2 + 48 + 92 * i; }
static float st_card_y(int cat, float h) { float y = st_stop_y((float)cat) - h / 2; if (y > 1040 - h) y = 1040 - h; if (y < 110) y = 110; return y; }

/* ---- a setting's choices: values and the words shown for them ---- */
#define MAXCH 32
typedef struct { const char *v[MAXCH], *lb[MAXCH]; int n, raw; const char *def; } Choices; /* raw: the words are names or numbers, never translated (but [0] of a font: Default) */
static void choices(const char *key, Choices *c) {
  memset(c, 0, sizeof *c);
  if (!strcmp(key, "subsPosPct")) { static char pv[29][4], pl[29][8]; if (!pv[0][0]) for (int i = 0; i < 29; i++) { snprintf(pv[i], 4, "%d", i + 2); snprintf(pl[i], 8, "%d%%", i + 2); }
    for (int i = 0; i < 29; i++) { c->v[i] = pv[i]; c->lb[i] = pl[i]; } c->n = 29; c->raw = 1; c->def = "8"; return; }
  if (!strcmp(key, "subsFont") || !strcmp(key, "subsFontAr")) { static char fv[SUBF_N][4]; int ar = key[8] != 0; if (!fv[0][0]) for (int i = 0; i < SUBF_N; i++) snprintf(fv[i], 4, "%d", i);
    for (int i = 0; i < SUBF_N; i++) { c->v[i] = fv[i]; c->lb[i] = ar ? SUBF_AR[i] : SUBF_LAT[i]; } c->n = SUBF_N; c->raw = 2; c->def = "0"; return; }
  c->n = settings_player_choices(key, c->v, c->lb, MAXCH, &c->def); }
static const char *ch_word(const Choices *c, int i) { return c->raw == 1 || (c->raw == 2 && i) ? c->lb[i] : T(c->lb[i]); }
static int ch_index(const Choices *c, const char *key) { const char *cur = store_get(key, c->def); for (int i = 0; i < c->n; i++) if (!strcasecmp(c->v[i], cur)) return i; for (int i = 0; i < c->n; i++) if (!strcmp(c->v[i], c->def)) return i; return 0; }
static int font_wt(const char *key, int i, int w) { if (!strcmp(key, "subsFont")) return text_sub_weight(w, i, 0); if (!strcmp(key, "subsFontAr")) return text_sub_weight(w, 0, i); return w; } /* a font's name in that font */
static int fit_px(const char *s, float room, int px, int wt) { while (px > 16 && text_width(s, px, wt, 0) > room) px--; return px; } /* words too long for their place: smaller, never cut */

/* ---- the card's layout (x across its 380, y from its top) ---- */
enum { IK_OPT, IK_SW, IK_SWITCH, IK_STEP, IK_CHIP, IK_ROW, IK_HEAD }; /* ROW: a row's plate and name (its swatches stand on it); HEAD: a quiet line over a group */
typedef struct { int kind, ci, nl, stack, px, grey; float x, y, w, h, room, vw; const char *lb, *val, *key; } SItem; /* ci: a switch's own motion; vw: a stepper's value's room; px: its words' size; grey: it can't change what shows (the line under it says why) */
typedef struct { int cat, n, tl, bl; float h, bodyY; SItem it[40]; } SLay;
static SLay SL, SLo; /* the card shown, and the one it is crossfading from (a move along the rail) */
static struct { int on, film, cat, inCard, sel, cdir, arabic, demo; double openAt, restAt, stepAt, skipAt, nextAt; int stepItem, stepDir, skipMode; unsigned laySer, layLg; int layCat, layFix;
  Tween in, rk, ry, cy, ch, cf, inK, fx, fy, fw, fh, fr, ff, sk[NCATS], zoom, bars, cmp, swk[NSW]; Nudge nudge;
  char art[640], artId[24]; int artFell; GfxTarget gl[3]; GLuint glSrc; } PS;
/* (in: the frame's own fade; rk: the rail and card in; ry: the rail's lit stop; cy, ch: the card's top and height; cf: its
   words fading in; inK: the focus in the card; f*: the focus light's box, corner and fill; sk: each stop's preview
   showing; zoom, bars: the Picture stop's film; cmp: the next-up card becoming compact) */
static int focusable(const SItem *t) { return t->kind != IK_ROW && t->kind != IK_HEAD; }
static int previews(const SItem *t) { return (t->kind == IK_OPT || t->kind == IK_SW || t->kind == IK_CHIP) && t->val && t->key; }
static float step_vw(const char *key) { Choices c; choices(key, &c); float m = 0; for (int i = 0; i < c.n; i++) { float w = text_width(ch_word(&c, i), 26, font_wt(key, i, 700), 0); if (w > m) m = w; } return m > 196 ? 196 : m < 56 ? 56 : m; } /* its widest value (a long font name: drawn smaller in 196) */
static int word_fits(const char *s, float room, int px, int weight) { /* every word of it within the room (a wrap never cuts a word) */
  char w[256]; size_t n = 0; for (const char *p = s;; p++) { if (*p == ' ' || !*p) { w[n] = 0; if (n && text_width(w, px, weight, 0) > room) return 0; n = 0; if (!*p) break; } else if (n < sizeof w - 1) w[n++] = *p; } return 1; }
static SItem *si_add(SLay *L, int kind, float x, float y, float w, float h, const char *lb, const char *key, const char *val) {
  static SItem none; if (L->n >= 40) return &none; SItem *t = &L->it[L->n++]; memset(t, 0, sizeof *t); t->kind = kind; t->x = x; t->y = y; t->w = w; t->h = h; t->lb = lb; t->key = key; t->val = val; t->nl = 1; t->px = 26; return t; }
/* a row of the card at y, its control at its far end (ctrl wide); returns its height (the next one 12 below it) */
static float si_row(SLay *L, int kind, float y, const char *lb, const char *key, const char *val, float ctrl) {
  SItem *t = si_add(L, kind, 0, y, ST_W, 64, lb, key, val); const char *s = T(lb); t->room = ST_W - 56 - (ctrl > 0 ? ctrl + 16 : 0);
  if (kind == IK_STEP) t->vw = ctrl - 2 * (28 + 10);
  if (text_width(s, 26, 500, 0) <= t->room) return t->h;
  if (kind != IK_STEP && kind != IK_ROW && word_fits(s, t->room, 26, 500)) { int nl = text_wrap_count(s, t->room, 4, 26, 500, 0); if (nl <= 3) { t->nl = nl; t->h = nl == 2 ? 94 : 124; return t->h; } } /* (two lines, three for the longest languages) */
  /* its words over its control (a stepper's then takes the row's whole width): as many lines as they need */
  t->stack = 1; t->room = ST_W - 56; if (kind == IK_STEP) t->vw = ST_W - 56 - 2 * (28 + 10);
  if (!word_fits(s, t->room, 26, 500)) t->px = fit_px(s, t->room, 26, 500); else { int nl = text_wrap_count(s, t->room, 4, 26, 500, 0); t->nl = nl < 1 ? 1 : nl > 3 ? 3 : nl; }
  t->h = 14 + t->nl * ROW_LH + 64; return t->h; }
static float si_opts(SLay *L, float y, const char *key) { Choices c; choices(key, &c); for (int i = 0; i < c.n; i++) y += si_row(L, IK_OPT, y, c.lb[i], key, c.v[i], 28) + 12; return y; }
static float si_step(SLay *L, float y, const char *lb, const char *key) { return y + si_row(L, IK_STEP, y, lb, key, NULL, 2 * (28 + 10) + step_vw(key)) + 12; }
static float si_swatches(SLay *L, float y, const char *lb, const char *key) { Choices c; choices(key, &c); float cw = c.n * 44 + (c.n - 1) * 16.0f; float h = si_row(L, IK_ROW, y, lb, key, NULL, cw); SItem *r = &L->it[L->n - 1];
  for (int i = 0; i < c.n; i++) { SItem *t = si_add(L, IK_SW, ST_W - 28 - cw + i * 60.0f, y + (r->stack ? r->h - 58 : (r->h - 44) / 2), 44, 44, c.lb[i], key, c.v[i]); t->ci = i; }
  return y + h + 12; }
static void st_layout(SLay *L, int cat) {
  memset(L, 0, sizeof *L); L->cat = cat; int nsw = 0;
  L->tl = text_wrap_count(T(CAT_NAME[cat]), ST_W, 2, 32, 600, 0); if (L->tl < 1) L->tl = 1;
  float y = 92 + (L->tl - 1) * 40;
  switch (cat) {
  case C_SUBS: y = si_step(L, y, "Size", "subtitleSize"); y = si_step(L, y, "Position", "subsPosPct");
    y = si_swatches(L, y, "Colour", "subsColor"); y = si_swatches(L, y, "Outline", "subsOutlineColor");
    y = si_step(L, y, "Background", "subsBgStyle"); y = si_step(L, y, "Brightness", "subsBright");
    if (PS.arabic) y = si_step(L, y, "Arabic font", "subsFontAr"); else y = si_step(L, y, "Font", "subsFont");
    y += si_row(L, IK_SWITCH, y, "Styled subtitles", "subsAssStyle", NULL, 72) + 12; L->it[L->n - 1].ci = nsw++;
    if (PS.layFix) L->it[L->n - 1].grey = 1; /* the film's subtitles are pictures, or the TV draws them: the switch greyed (the tray's Style tab says why; a line here made the card too tall in several languages) */
    break;
  case C_SEEK:
    if (pstudio_prev_can()) { y += si_row(L, IK_SWITCH, y, "Previews on the seek bar", "seekPreviews", NULL, 72) + 12; L->it[L->n - 1].ci = nsw++; /* (only where this app can make them, as in Settings) */
      if (strcmp(store_get("seekPreviews", "true"), "false")) y = si_step(L, y, "Load previews before playing", "seekPreviewsWait"); } /* (while they are on: how much of the film has them before it starts) */
    y += si_row(L, IK_SWITCH, y, "Chapters", "showChapters", NULL, 72) + 12; L->it[L->n - 1].ci = nsw++;
    { SItem *hd = si_add(L, IK_HEAD, 0, y + 8, ST_W, 30, "Seek step", NULL, NULL); hd->nl = text_wrap_count(T("Seek step"), ST_W, 2, 24, 500, 0); if (hd->nl < 1) hd->nl = 1; hd->h = hd->nl * 30.0f; y += 8 + hd->h + 10; }
    { Choices c; choices("seekStep", &c); float widest = 0; for (int i = 0; i < c.n; i++) widest = fmaxf(widest, text_width(T(c.lb[i]), 26, 700, 0));
      int per = c.n ? c.n : 1; float cw = (ST_W - (per - 1) * 10.0f) / per; if (widest > cw - 12 && per > 3) { per = 3; cw = (ST_W - 2 * 10.0f) / 3; } /* (a language whose seconds are a word: three a line) */
      for (int i = 0; i < c.n; i++) { SItem *t = si_add(L, IK_CHIP, (i % per) * (cw + 10), y + (i / per) * 74.0f, cw, 60, c.lb[i], "seekStep", c.v[i]); t->px = fit_px(T(c.lb[i]), cw - 12, 26, 700); }
      y += ((c.n + per - 1) / per) * 74.0f - 14 + 12; } break;
  case C_PICT: y = si_opts(L, y, "aspectMode"); y = si_step(L, y, "Noise & grain removal", "noiseClean"); break;
  case C_NEXT: y = si_opts(L, y, "nextCard"); break;
  case C_SKIP: y = si_opts(L, y, "skipIntro"); break;
  case C_APPLY: L->bodyY = y; L->bl = text_wrap_count(T(APPLY_BODY), ST_W, 5, 24, 400, 0); y += L->bl * 32 + 12; break;
  }
  L->h = y - 12 + 30; }
static void st_build(void) { /* made again only when a setting, the language or the stop changes */
  int fx = PS.film ? player_studio_sub_fixed() : 0; /* (over a film: whether its subtitles can take a style) */
  if (PS.layCat == PS.cat && PS.laySer == store_serial() && PS.layLg == i18n_gen() && PS.layFix == fx && SL.h > 0) return;
  PS.layCat = PS.cat; PS.laySer = store_serial(); PS.layLg = i18n_gen(); PS.layFix = fx; st_layout(&SL, PS.cat); }
static int st_first(void) { for (int i = 0; i < SL.n; i++) if (focusable(&SL.it[i])) return i; return 0; }
static const char *kept_of(const SItem *t) { Choices c; choices(t->key, &c); return store_kept(t->key, c.def); }
static int is_kept(const SItem *t) { return t->key && t->val && !strcasecmp(t->val, kept_of(t)); }
static int st_kept_item(void) { for (int i = 0; i < SL.n; i++) if (previews(&SL.it[i]) && SL.it[i].kind != IK_SW && is_kept(&SL.it[i])) return i; return st_first(); } /* (a card of choices opens on the kept one; Subtitles on its first row) */
/* the next choice that way: Up / Down the nearest below or above (its column first), Left / Right on the same line */
static int st_find(int from, int k) {
  const SItem *a = &SL.it[from]; float ax = a->x + a->w / 2, ay = a->y + a->h / 2, bs = 1e9f; int best = -1;
  for (int i = 0; i < SL.n; i++) { if (i == from || !focusable(&SL.it[i])) continue; const SItem *c = &SL.it[i]; float dx = c->x + c->w / 2 - ax, dy = c->y + c->h / 2 - ay, sc;
    if (k == K_UP || k == K_DOWN) { if (k == K_UP ? c->y + c->h > a->y + 1 : c->y < a->y + a->h - 1) continue; sc = fabsf(dy) + 0.6f * fabsf(dx); }
    else { if (fabsf(dy) > fmaxf(a->h, c->h) / 2 || (k == K_LEFT ? dx >= -1 : dx <= 1)) continue; sc = fabsf(dx); }
    if (sc < bs) { bs = sc; best = i; } }
  return best; }
static float st_rad(const SItem *t) { return t->h / 2 < 32 ? t->h / 2 : 32; }
static void st_focus_box(const SItem *t, float *x, float *y, float *w, float *h, float *r, float *f) {
  if (t->kind == IK_SW) { *x = t->x - 7; *y = t->y - 7; *w = t->w + 14; *h = t->h + 14; *r = *w / 2; *f = 0; }
  else { *x = t->x; *y = t->y; *w = t->w; *h = t->h; *r = st_rad(t); *f = 1; } }
static void st_sel(int i) { if (i == PS.sel) return; PS.sel = i; PS.restAt = app_now(); }
/* the card's words crossfading (and sliding 10 px the way the rail moved) while its height and place glide (0.22 s) */
static void st_fade_from(int dir) { SLo = SL; PS.cdir = dir; tween_set(&PS.cf, 0); tween_to(&PS.cf, 1, 0.24f, EASE_SNAP); }
static void st_set_cat(int c) { if (c == PS.cat || c < 0 || c >= NCATS) return; int dir = c > PS.cat ? 1 : -1; st_build(); st_fade_from(dir);
  PS.cat = c; tween_to(&PS.ry, (float)c, 0.16f, EASE_SNAP); PS.restAt = app_now(); if (c == C_SKIP) PS.skipAt = app_now(); if (c == C_NEXT) PS.nextAt = app_now(); st_build(); }
static void st_enter_card(int at) { st_build(); int i = at >= 0 && at < SL.n && focusable(&SL.it[at]) ? at : st_kept_item(); PS.inCard = 1; PS.sel = i; PS.restAt = app_now();
  /* the focus light travels from the rail's stop into the card (0.16 s) */
  float sx = ST_RX + ST_RW / 2 - (ST_CX + ST_IN) - 36, sy = st_stop_y((float)PS.cat) - PS.cy.v - 36, x, y, w, h, r, f; st_focus_box(&SL.it[i], &x, &y, &w, &h, &r, &f);
  if (PS.inK.v < 0.02f) { tween_set(&PS.fx, sx); tween_set(&PS.fy, sy); tween_set(&PS.fw, 72); tween_set(&PS.fh, 72); tween_set(&PS.fr, 36); tween_set(&PS.ff, f); } }

/* ---- the title's own pictures: its backdrops without words (TMDB), for the seek bar's previews and the next card's
   picture, so they are scenes of the film, never a part of one picture cut and moved about ---- */
#define NSC 8
static struct { char id[24]; unsigned gen; int n; char url[NSC][160]; } SC;
static void sc_images(int st, const unsigned char *b, size_t n, void *ud) { (void)n;
  if ((unsigned)(uintptr_t)ud != SC.gen) return; cJSON *j = st == 200 ? net_json(b) : NULL; const cJSON *bd = j ? cJSON_GetObjectItemCaseSensitive(j, "backdrops") : NULL, *e;
  for (int pass = 0; pass < 2; pass++) cJSON_ArrayForEach(e, bd) { if (SC.n >= NSC) break; const cJSON *l = cJSON_GetObjectItemCaseSensitive(e, "iso_639_1"), *f = cJSON_GetObjectItemCaseSensitive(e, "file_path");
    int words = l && cJSON_IsString(l); if (words != pass || !cJSON_IsString(f)) continue; snprintf(SC.url[SC.n++], sizeof SC.url[0], "https://image.tmdb.org/t/p/w500%s", f->valuestring); } /* (those without words first) */
  if (j) net_json_free(j); fprintf(stderr, "[pstudio] %d scenes of %s\n", SC.n, SC.id); }
static void sc_find(int st, const unsigned char *b, size_t n, void *ud) { (void)n;
  if ((unsigned)(uintptr_t)ud != SC.gen) return; cJSON *j = st == 200 ? net_json(b) : NULL; const char *kind = "movie"; const cJSON *r = j ? cJSON_GetObjectItemCaseSensitive(j, "movie_results") : NULL;
  if (!cJSON_GetArraySize(r)) { r = j ? cJSON_GetObjectItemCaseSensitive(j, "tv_results") : NULL; kind = "tv"; }
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(r, 0), "id");
  if (cJSON_IsNumber(id)) { char p[96]; snprintf(p, sizeof p, "/%s/%d/images?include_image_language=null,en", kind, id->valueint); tmdb_request(p, sc_images, (void *)(uintptr_t)SC.gen); }
  if (j) net_json_free(j); }
static void scenes_for(const char *id) { char k[24]; size_t l = id ? strcspn(id, ":") : 0; if (l >= sizeof k) l = sizeof k - 1; snprintf(k, sizeof k, "%.*s", (int)l, id ? id : "");
  if (!strcmp(k, SC.id)) return; snprintf(SC.id, sizeof SC.id, "%s", k); SC.n = 0; SC.gen++;
  if (strncmp(k, "tt", 2) || !tmdb_has_key()) return; char p[80]; snprintf(p, sizeof p, "/find/%s?external_source=imdb_id", k); tmdb_request(p, sc_find, (void *)(uintptr_t)SC.gen); }
const char *pstudio_scene(int i) { return SC.n ? SC.url[((i % SC.n) + SC.n) % SC.n] : NULL; }

/* ---- open, close, keep ---- */
static const char *demo_art(const char *file) { static char b[640]; snprintf(b, sizeof b, "file://%s/guide/%s", plat_asset_dir(), file); return b; }
static void pick_art(void) { /* the still: the last thing watched, else a title from Home, else the app's own picture */
  PS.art[0] = PS.artId[0] = 0; PS.artFell = 0; char b[512];
  { ItemList cw; if (lib_cw_items(&cw) > 0 && sb_bg_mid(&cw.items[0], b, sizeof b)[0]) { snprintf(PS.art, sizeof PS.art, "%s", b); snprintf(PS.artId, sizeof PS.artId, "%s", cw.items[0].id); } itemlist_clear(&cw); }
  if (!PS.art[0]) { static Item it; char rn[8]; if (board_sample(&it, 1, rn, 0) > 0 && sb_bg_mid(&it, b, sizeof b)[0]) { snprintf(PS.art, sizeof PS.art, "%s", b); snprintf(PS.artId, sizeof PS.artId, "%s", it.id); } }
  scenes_for(PS.artId);
  if (!PS.art[0]) { snprintf(PS.art, sizeof PS.art, "%s", demo_art("demo1.bg.webp")); PS.artFell = 1; } }
static void demo_end(void);
static void ps_open(int stop, int film) {
  demo_end(); PS.on = 1; PS.film = film; PS.cat = stop < 0 || stop >= NCATS ? 0 : stop; PS.inCard = 0; PS.sel = 0; PS.openAt = PS.restAt = PS.skipAt = PS.nextAt = app_now(); PS.skipMode = -1; PS.stepItem = -1; PS.arabic = player_studio_arabic();
  tween_set(&PS.ry, (float)PS.cat); tween_set(&PS.cf, 1); SLo.n = 0; PS.layCat = -1; st_build(); tween_set(&PS.ch, SL.h); tween_set(&PS.cy, st_card_y(PS.cat, SL.h)); tween_set(&PS.inK, 0); tween_set(&PS.rk, 0);
  for (int i = 0; i < NCATS; i++) tween_set(&PS.sk[i], 0); tween_set(&PS.zoom, 1); tween_set(&PS.bars, 0); tween_set(&PS.cmp, !strcmp(store_get("nextCard", "large"), "compact") ? 1 : 0);
  for (int i = 0; i < SL.n; i++) if (SL.it[i].kind == IK_SWITCH && SL.it[i].ci < NSW) tween_set(&PS.swk[SL.it[i].ci], strcmp(store_get(SL.it[i].key, "true"), !strcmp(SL.it[i].key, "subsAssStyle") ? "plain" : "false") ? 1 : 0);
  if (!film) pick_art(); else scenes_for(player_studio_id());
  sound_play(SND_TAB); fprintf(stderr, "[pstudio] open: %s, %s\n", CAT_NAME[PS.cat], film ? "over the film" : "from Settings"); }
void pstudio_open(int stop) { if (PS.on || player_open()) return; ps_open(stop, 0); app_overlay = &pstudioScreen; }
void pstudio_open_film(void) { if (PS.on) return; player_studio_enter(); if (!player_studio_film()) return; ps_open(C_SUBS, 1); }
static void ps_close(int apply) { if (!PS.on) return; PS.on = 0; PS.inCard = 0; store_preview_clear(); /* (every preview gone: the kept values) */
  sound_play(apply ? SND_TOGGLE : SND_TAB); fprintf(stderr, "[pstudio] %s\n", apply ? "apply" : "closed");
  if (PS.film) player_studio_leave(0); }
void pstudio_abort(void) { if (!PS.on && PS.rk.v <= 0.001f) return; int was = PS.on; PS.on = 0; PS.inCard = 0; store_preview_clear(); tween_set(&PS.rk, 0); tween_set(&PS.in, 0); if (was && PS.film) player_studio_leave(1); }
int pstudio_showing(void) { return PS.on || PS.rk.v > 0.001f || PS.in.v > 0.001f; }
int pstudio_covers(void) { return PS.on && !PS.film && PS.in.v >= 0.999f && app_overlay == &pstudioScreen; }
int pstudio_on_subs(void) { return PS.on && PS.cat == C_SUBS; }
/* a stepper's step, a switch's flip: kept at once */
static void st_step(SItem *t, int dir) { Choices c; choices(t->key, &c); int i = ch_index(&c, t->key) + dir; if (i < 0 || i >= c.n) { nudge_start(&PS.nudge, dir > 0 ? K_RIGHT : K_LEFT); return; }
  settings_apply_pref(t->key, c.v[i]); PS.stepItem = (int)(t - SL.it); PS.stepDir = dir; PS.stepAt = app_now(); sound_play(SND_TOGGLE); }
static int sw_on(const SItem *t) { return strcmp(store_get(t->key, "true"), !strcmp(t->key, "subsAssStyle") ? "plain" : "false") != 0; }
static void st_flip(SItem *t) { if (t->grey) { nudge_start(&PS.nudge, K_OK); return; } /* (greyed: these subtitles can't take it) */ int on = sw_on(t); settings_apply_pref(t->key, !strcmp(t->key, "subsAssStyle") ? (on ? "plain" : "styled") : (on ? "false" : "true")); sound_play(SND_TOGGLE); }
static void st_commit(const SItem *t) { store_preview(t->key, NULL); if (is_kept(t)) { nudge_start(&PS.nudge, K_OK); return; } settings_apply_pref(t->key, t->val); sound_play(SND_TOGGLE); }
int pstudio_key(int k) {
  if (!PS.on) return 0;
  if (!PS.inCard) {
    if (PS.cat == C_APPLY && (k == K_OK || k == K_LEFT)) { ps_close(1); return 1; } /* Apply: everything kept, closed */
    if (k == K_UP || k == K_DOWN) { int j = PS.cat + (k == K_DOWN ? 1 : -1); if (j >= 0 && j < NCATS) { st_set_cat(j); sound_play(SND_FOCUS); } else nudge_start(&PS.nudge, k); } /* (no wrap) */
    else if (k == K_OK || k == K_LEFT) { st_enter_card(-1); sound_play(SND_FOCUS); } /* (toward the picture) */
    else if (k == K_BACK) ps_close(0);
    else nudge_start(&PS.nudge, k);
    return 1; }
  st_build(); if (PS.sel >= SL.n || !focusable(&SL.it[PS.sel])) PS.sel = st_first(); SItem *t = &SL.it[PS.sel];
  if (k == K_BACK) { PS.inCard = 0; sound_play(SND_TAB); return 1; } /* (to the rail: an unkept preview is undone) */
  if ((k == K_LEFT || k == K_RIGHT) && t->kind == IK_STEP) { st_step(t, k == K_RIGHT ? 1 : -1); return 1; }
  if (k == K_OK) { if (previews(t)) st_commit(t); else if (t->kind == IK_SWITCH) st_flip(t); else nudge_start(&PS.nudge, k); return 1; }
  if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) { int j = st_find(PS.sel, k);
    if (j >= 0) { st_sel(j); sound_play(SND_FOCUS); } else if (k == K_RIGHT) PS.inCard = 0; else nudge_start(&PS.nudge, k); } /* (toward the edge from the last column: the rail) */
  return 1; }
static int ov_key(int k) { if (!PS.on) { app_overlay = NULL; app_key(app_mirror_key(k), 1, 0); return 1; } /* on its way out: the key is the page's */
  pstudio_key(k); return 1; }

/* ---- the pointer: the stops, the choices, a stepper's two ends ---- */
enum { H_STOP, H_ITEM, H_LESS, H_MORE };
static struct { float x, y, w, h; int type, i; } HR[64]; static int nHR;
static void hr_focus(int type, int i) {
  if (!PS.on) return;
  if (type == H_STOP) { if (PS.inCard) PS.inCard = 0; st_set_cat(i); return; }
  if (i < 0 || i >= SL.n || !focusable(&SL.it[i])) return; if (!PS.inCard) st_enter_card(i); else st_sel(i); }
static void hr_act(int type, int i) {
  if (!PS.on) return; hr_focus(type, i);
  if (type == H_STOP) { if (PS.cat == C_APPLY) ps_close(1); else st_enter_card(-1); return; }
  if (i < 0 || i >= SL.n) return; SItem *t = &SL.it[i];
  if (type == H_LESS || type == H_MORE) { if (t->kind == IK_STEP) st_step(t, type == H_MORE ? 1 : -1); return; }
  if (previews(t)) st_commit(t); else if (t->kind == IK_SWITCH) st_flip(t); }
static void hr_add(float x, float y, float w, float h, int type, int i) {
  if (!PS.on) return; if (nHR < 64) { HR[nHR].x = x; HR[nHR].y = y; HR[nHR].w = w; HR[nHR].h = h; HR[nHR].type = type; HR[nHR].i = i; nHR++; }
  if (!PS.film) hit_add(x, y, w, h, hr_focus, hr_act, type, i); } /* (over Settings: the page's own pointer; over a film the player hands it over: pstudio_ptr) */
void pstudio_ptr(float x, float y, int down) { if (!PS.on) return;
  for (int k = nHR - 1; k >= 0; k--) if (x >= HR[k].x && x <= HR[k].x + HR[k].w && y >= HR[k].y && y <= HR[k].y + HR[k].h) { if (down) hr_act(HR[k].type, HR[k].i); else hr_focus(HR[k].type, HR[k].i); return; } }

/* ---- each frame ---- */
static void ps_previews(void) { /* the focused choice shown in place of the kept one */
  static const char *const K[] = { "subsColor", "subsOutlineColor", "seekStep", "aspectMode", "nextCard", "skipIntro" };
  const SItem *t = PS.on && PS.inCard && PS.sel < SL.n ? &SL.it[PS.sel] : NULL;
  for (size_t i = 0; i < sizeof K / sizeof K[0]; i++) store_preview(K[i], t && previews(t) && !strcmp(t->key, K[i]) ? t->val : NULL); }
static void glass_free(void) { for (int i = 0; i < 3; i++) if (PS.gl[i].fbo) gfx_target_free(&PS.gl[i]); PS.glSrc = 0; }
static void ps_tick(float dt) {
  static unsigned seen; if (seen == app_frame()) return; seen = app_frame(); double now = app_now();
  if (PS.on && PS.film && !player_studio_film()) pstudio_abort(); /* (the film closed under it: a phone's stop, an error) */
  tween_to(&PS.in, PS.on ? 1 : 0, PS.on ? 0.26f : 0.2f, EASE_CSS_EASE); tween_tick(&PS.in, dt);
  if (PS.on) { if (now - PS.openAt >= 0.06) tween_to(&PS.rk, 1, 0.28f, EASE_SNAP); } else tween_to(&PS.rk, 0, 0.16f, EASE_CSS_EASEIN); tween_tick(&PS.rk, dt); /* in 40 px from the edge; out quicker */
  tween_tick(&PS.ry, dt); tween_tick(&PS.cf, dt); nudge_tick(&PS.nudge, dt);
  { float in = PS.on && PS.inCard ? 1 : 0; tween_to(&PS.inK, in, 0.16f, EASE_SNAP); tween_tick(&PS.inK, dt); }
  if (!pstudio_showing()) { if (PS.gl[0].fbo) glass_free(); return; }
  ps_previews(); /* (closed, or between a demo's frames: none) */
  st_build(); if (PS.sel >= SL.n || !focusable(&SL.it[PS.sel])) PS.sel = st_first();
  { float y = st_card_y(PS.cat, SL.h); if (PS.ch.to != SL.h) tween_to(&PS.ch, SL.h, 0.22f, EASE_SNAP); if (PS.cy.to != y) tween_to(&PS.cy, y, 0.22f, EASE_SNAP); tween_tick(&PS.ch, dt); tween_tick(&PS.cy, dt); } /* (the card's height and place follow its stop) */
  if (PS.inCard && PS.sel < SL.n) { float x, y, w, h, r, f; st_focus_box(&SL.it[PS.sel], &x, &y, &w, &h, &r, &f); tween_to(&PS.fx, x, 0.16f, EASE_SNAP); tween_to(&PS.fy, y, 0.16f, EASE_SNAP); tween_to(&PS.fw, w, 0.16f, EASE_SNAP); tween_to(&PS.fh, h, 0.16f, EASE_SNAP); tween_to(&PS.fr, r, 0.16f, EASE_SNAP); tween_to(&PS.ff, f, 0.16f, EASE_SNAP); }
  tween_tick(&PS.fx, dt); tween_tick(&PS.fy, dt); tween_tick(&PS.fw, dt); tween_tick(&PS.fh, dt); tween_tick(&PS.fr, dt); tween_tick(&PS.ff, dt);
  for (int i = 0; i < SL.n; i++) if (SL.it[i].kind == IK_SWITCH && SL.it[i].ci < NSW) tween_to(&PS.swk[SL.it[i].ci], sw_on(&SL.it[i]) ? 1 : 0, 0.16f, EASE_SNAP);
  for (int i = 0; i < NSW; i++) tween_tick(&PS.swk[i], dt);
  for (int i = 0; i < NCATS; i++) { tween_to(&PS.sk[i], PS.on && PS.cat == i ? 1 : 0, 0.24f, EASE_CSS_EASE); tween_tick(&PS.sk[i], dt); }
  /* the Picture stop's film: Original the whole picture, Fill and Zoom grown as apply_aspect grows a 16:9 file (1.12, and
     2.39 : 1 filling the screen); off the stop the still fills the frame again */
  { const char *a = store_get("aspectMode", "fit"); int on = PS.on && PS.cat == C_PICT; float z = !on ? 1 : !strcmp(a, "fill") ? 1.12f : !strcmp(a, "zoom") ? 2.39f / (SB_W / SB_H) : 1;
    tween_to(&PS.zoom, z, 0.42f, EASE_CSS_IO); tween_tick(&PS.zoom, dt); tween_to(&PS.bars, on ? 1 : 0, 0.36f, EASE_CSS_IO); tween_tick(&PS.bars, dt); }
  tween_to(&PS.cmp, !strcmp(store_get("nextCard", "large"), "compact") ? 1 : 0, 0.42f, EASE_CSS_IO); tween_tick(&PS.cmp, dt);
  { const char *m = store_get("skipIntro", "auto"); int mode = !strcmp(m, "off") ? 0 : !strcmp(m, "show") ? 2 : 1; if (mode != PS.skipMode) { PS.skipMode = mode; PS.skipAt = now; } } /* (another way chosen: its scene from the start) */
}
static void ov_tick(float dt) { if (dmOn) { if (app_overlay == &pstudioScreen) app_overlay = NULL; return; } ps_tick(dt); if (!PS.on && !pstudio_showing() && app_overlay == &pstudioScreen) app_overlay = NULL; }

/* ---- drawing ---- */
/* the still's blurred copy, for the rail's and the card's glass: made once when the still comes (or changes) */
static GLuint glass_tex(GLuint bt, float asp) {
  if (!bt || asp <= 0) return 0; if (bt == PS.glSrc && PS.gl[1].fbo) return PS.gl[1].tex;
  int W = 480, H = 270, bw = W / 2, bh = H / 2;
  for (int i = 0; i < 3; i++) { int tw = i ? bw : W, th = i ? bh : H; if (!PS.gl[i].fbo && !gfx_target_create(&PS.gl[i], tw, th)) return 0; }
  float u0, v0, u1, v1; img_cover_uv(asp, SB_W / SB_H, 0, &u0, &v0, &u1, &v1);
  gfx_target_begin(&PS.gl[0], PAGE); gfx_image(bt, 0, 0, SB_W, SB_H, 0, WHITE_A(255), u0, v0, u1, v1); gfx_rect(0, 0, SB_W, SB_H, BLACK_A(46)); gfx_target_end();
  gfx_target_begin(&PS.gl[1], PAGE); gfx_image(PS.gl[0].tex, 0, 0, SB_W, SB_H, 0, WHITE_A(255), 0, 1, 1, 0); gfx_target_end();
  gfx_blur_pass(&PS.gl[2], PS.gl[1].tex, bw, bh, 0, 1.0f); gfx_blur_pass(&PS.gl[1], PS.gl[2].tex, bw, bh, 1, 1.0f);
  PS.glSrc = bt; return PS.gl[1].tex; }
static GLuint glT; /* this frame's (0 over a film: the plain shell) */
static void st_glass(float x, float y, float w, float h, float r, float a, int seed) { if (a <= 0.003f) return;
  lglass_liquid(glT, x, y, w, h, r, x / SB_W, 1 - y / SB_H, (x + w) / SB_W, 1 - (y + h) / SB_H, a, 0, seed, 0);
  gfx_rrect(x, y, w, h, r, col_alpha(PAGE | 0xff000000u, (seed == 5 ? 0.5f : 0.3f) * a * (glT ? 1 : 0.9f))); } /* (a darker pane under the words: they read on any picture) */
static int dark_on(uint32_t c) { int R = (c >> 16) & 255, G = (c >> 8) & 255, B = c & 255; return 0.299f * R + 0.587f * G + 0.114f * B > 170; }
/* one choice of the card (X, Y: its place on the screen, already mirrored; i: which) */
static void st_item_draw(const SItem *t, int i, float X, float Y, int rtl, float a, int live) {
  int al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, kept = is_kept(t); float lx = rtl ? X + t->w - 28 : X + 28, ex = rtl ? X + 28 : X + t->w - 28; /* (lx: the words' start; ex: the far end) */
  uint32_t tc = WHITE_A((int)(240 * a));
  if (t->kind == IK_HEAD) { text_draw_wrapped(T(t->lb), rtl ? X + t->w : X, Y, t->w, t->nl, 24, 500, WHITE_A((int)(170 * a)), 0, al, 30); return; }
  if (t->kind == IK_SW) { uint32_t c = 0xff000000u | (unsigned)strtoul(t->val + 1, NULL, 16); float cx = X + t->w / 2, cy = Y + t->h / 2;
    gfx_circle(cx, cy, t->w / 2, col_alpha(c, a)); gfx_ring(X, Y, t->w, t->h, t->w / 2, 1.5f, WHITE_A((int)(70 * a))); /* (a thin edge: black shows on the dark glass) */
    if (kept) icon_draw("check", cx - 12, cy - 12, 24, dark_on(c) ? RGBA(20, 20, 28, (int)(235 * a)) : WHITE_A((int)(255 * a)));
    if (live) hr_add(X - 8, Y - 8, t->w + 16, t->h + 16, H_ITEM, i); return; }
  if (t->kind == IK_CHIP) { float rr = t->h / 2; gfx_rrect(X, Y, t->w, t->h, rr, WHITE_A((int)((kept ? 38 : 14) * a))); gfx_ring(X, Y, t->w, t->h, rr, 1, WHITE_A((int)((kept ? 60 : 24) * a)));
    text_draw(T(t->lb), X + t->w / 2, Y + t->h / 2 - text_line_height(t->px) / 2.0f, t->px, kept ? 700 : 500, WHITE_A((int)((kept ? 255 : 215) * a)), 0, 0, ALIGN_CENTER);
    if (kept) { float kx = rtl ? X - 4 : X + t->w - 18; gfx_circle(kx + 11, Y + 5, 11, RGBA(236, 236, 244, (int)(255 * a))); icon_draw("check", kx + 3, Y - 3, 16, RGBA(18, 17, 26, (int)(255 * a))); } /* the kept one: its tick on its corner */
    if (live) hr_add(X, Y, t->w, t->h, H_ITEM, i); return; }
  float rr = st_rad(t); gfx_rrect(X, Y, t->w, t->h, rr, WHITE_A((int)(14 * a))); gfx_ring(X, Y, t->w, t->h, rr, 1, WHITE_A((int)(24 * a)));
  float ty = t->stack ? Y + 14 + (ROW_LH - text_line_height(t->px)) / 2.0f : Y + t->h / 2 - t->nl * ROW_LH / 2 + (ROW_LH - text_line_height(t->px)) / 2.0f, cy = t->stack ? Y + t->h - 36 : Y + t->h / 2; /* (a control under its words when they don't fit side by side) */
  text_draw_wrapped(T(t->lb), lx, ty, t->room, t->nl, t->px, 500, tc, 0, al, ROW_LH);
  if (t->kind == IK_ROW) return; /* (its swatches are choices of their own) */
  if (live) hr_add(X, Y, t->w, t->h, H_ITEM, i);
  if (t->kind == IK_OPT) { if (kept) icon_draw("check", rtl ? ex : ex - 28, cy - 14, 28, tc); }
  else if (t->kind == IK_SWITCH) { float k = PS.swk[t->ci < NSW ? t->ci : 0].v, sw = 72, sh = 40, sx = rtl ? ex : ex - sw, sy = cy - sh / 2, kx = rtl ? sx + sw - 4 - 32 - (sw - 40) * k : sx + 4 + (sw - 40) * k;
    gfx_rrect(sx, sy, sw, sh, sh / 2, col_mix(WHITE_A((int)(46 * a)), WHITE_A((int)(235 * a)), k)); gfx_circle(kx + 16, sy + sh / 2, 16, col_mix(WHITE_A((int)(255 * a)), RGBA(22, 22, 30, (int)(255 * a)), k)); }
  else if (t->kind == IK_STEP) { Choices c; choices(t->key, &c); int ci = ch_index(&c, t->key); const char *vs = ch_word(&c, ci); int wt = font_wt(t->key, ci, 700), px = fit_px(vs, t->vw, 26, wt);
    /* [ < ]  value  [ > ]: Right is the next one (right to left: mirrored), an end's arrow faint */
    float d = rtl ? 1 : -1, moreX = rtl ? ex : ex - 28, vx = ex + d * (28 + 10 + t->vw / 2), lessX = rtl ? ex + 28 + 10 + t->vw + 10 : ex - 28 - 10 - t->vw - 10 - 28, iy = cy - 14;
    icon_draw(rtl ? "ps_chl" : "ps_chr", moreX, iy, 28, WHITE_A((int)((ci >= c.n - 1 ? 60 : 235) * a))); icon_draw(rtl ? "ps_chr" : "ps_chl", lessX, iy, 28, WHITE_A((int)((ci <= 0 ? 60 : 235) * a)));
    float sk = live && PS.stepItem == i ? clampf((float)((app_now() - PS.stepAt) / 0.16), 0, 1) : 1, se = 1 - (1 - sk) * (1 - sk); /* a step: the new value slides in the way it went */
    text_draw(vs, vx + (1 - se) * 10 * PS.stepDir * (rtl ? -1 : 1), cy - text_line_height(px) / 2.0f, px, wt, WHITE_A((int)(240 * a * (0.35f + 0.65f * se))), 0, 0, ALIGN_CENTER);
    if (live) { float lo = fminf(lessX, moreX) - 12, hi = fmaxf(lessX, moreX) + 28 + 12; int lf = lessX < moreX; /* its two halves: the nearer arrow's */
      hr_add(lf ? lo : vx, Y, lf ? vx - lo : hi - vx, t->h, H_LESS, i); hr_add(lf ? vx : lo, Y, lf ? hi - vx : vx - lo, t->h, H_MORE, i); } }
}
/* a card's whole content (live: the one shown now, with the focus light; else the one fading out) */
static void st_content(const SLay *L, float cx, float Y, float a, int live) {
  if (a <= 0.003f) return; int rtl = app_rtl(), al = rtl ? ALIGN_RIGHT : ALIGN_LEFT, cat = L->cat; float ax = rtl ? cx + ST_W : cx;
  text_draw_wrapped(T(CAT_NAME[cat]), ax, Y + 62 - 32 * 0.97f, ST_W, L->tl, 32, 600, WHITE_A((int)(250 * a)), 0, al, 40);
  if (cat == C_APPLY) text_draw_wrapped(T(APPLY_BODY), ax, Y + L->bodyY, ST_W, L->bl, 24, 400, WHITE_A((int)(200 * a)), 0, al, 32);
  for (int i = 0; i < L->n; i++) { const SItem *t = &L->it[i]; if (t->kind == IK_SW) continue; if (t->grey) gfx_opacity_push(0.38f); /* (as the player's tray greys what these subtitles can't take) */ st_item_draw(t, i, rtl ? cx + ST_W - t->x - t->w : cx + t->x, Y + t->y, rtl, a, live); if (t->grey) gfx_opacity_pop(); }
  if (live && PS.inK.v > 0.003f) { float fk = PS.inK.v, fX = rtl ? cx + ST_W - PS.fx.v - PS.fw.v : cx + PS.fx.v, fY = Y + PS.fy.v; /* the focus: a white light (never the accent), its fill under the words */
    gfx_opacity_push(fk * a); if (PS.ff.v > 0.01f) gfx_rrect(fX, fY, PS.fw.v, PS.fh.v, PS.fr.v, WHITE_A((int)(48 * PS.ff.v))); gfx_ring(fX, fY, PS.fw.v, PS.fh.v, PS.fr.v, 2.5f, WHITE_A(255)); gfx_opacity_pop(); }
  for (int i = 0; i < L->n; i++) { const SItem *t = &L->it[i]; if (t->kind != IK_SW) continue; st_item_draw(t, i, rtl ? cx + ST_W - t->x - t->w : cx + t->x, Y + t->y, rtl, a, live); } }
/* the card: its glass as tall as its content, the content crossfading (and sliding 10 px the way the rail moved) when the
   stop changes, while the height and place glide */
static void st_card_draw(float vis, float slide) {
  float X = MXR(ST_CX, ST_CW) + slide + nudge_x(&PS.nudge) * 0.5f, Y = PS.cy.v + nudge_y(&PS.nudge) * 0.5f, H = PS.ch.v, cx = X + ST_IN, k = PS.cf.v;
  st_glass(X, Y, ST_CW, H, 36, vis, 5); if (vis <= 0.003f) return;
  gfx_clip_push(X, Y - 12, ST_CW, H + 12); /* (a chip's tick sits on its corner: never cut at the card's top) */
  if (k < 0.999f) { float oa = vis * (1 - ease_apply(EASE_CSS_EASE, clampf(k / 0.6f, 0, 1))); if (oa > 0.003f) { gfx_offset_push(0, -10 * PS.cdir * k); st_content(&SLo, cx, Y, oa, 0); gfx_offset_pop(); } }
  float na = vis * (k < 0.999f ? ease_apply(EASE_CSS_EASE, clampf((k - 0.25f) / 0.75f, 0, 1)) : 1); if (na > 0.003f) { float dy = 10 * PS.cdir * (1 - k); if (dy != 0) gfx_offset_push(0, dy); st_content(&SL, cx, Y, na, 1); if (dy != 0) gfx_offset_pop(); }
  gfx_clip_pop(); }
/* the rail: a stop per card (the last, Apply), the lit disc gliding between them, each icon brightening as it nears */
static void st_rail_draw(float vis, float slide) {
  float H = st_rail_h(), Y = 576 - H / 2, X = MXR(ST_RX, ST_RW) + slide, cx = X + ST_RW / 2;
  st_glass(X, Y, ST_RW, H, 48, vis, 4); if (vis <= 0.003f) return; gfx_opacity_push(vis);
  { float dy = st_stop_y(PS.ry.v), in = PS.inK.v; gfx_circle(cx, dy, 36, WHITE_A((int)(66 - 30 * in))); if (in < 0.997f) gfx_ring(cx - 36, dy - 36, 72, 72, 36, 2.5f, WHITE_A((int)(255 * (1 - in)))); } /* (focused: 26 % and a white edge; open with the focus in the card: 14 %) */
  for (int i = 0; i < NCATS; i++) { float sy = st_stop_y((float)i), e = 1 - fabsf((float)i - PS.ry.v); e = e < 0 ? 0 : e; icon_draw(CAT_ICON[i], cx - 15, sy - 15, 30, WHITE_A((int)(153 + 102 * e))); hr_add(X, sy - 46, ST_RW, 92, H_STOP, i); }
  gfx_opacity_pop(); }
/* what it is, quietly, at the leading top (the film's own corner stays clear: the clock's, over a film, is not shown) */
static void st_capsule(float vis) {
  if (vis <= 0.003f) return; const char *s = T("Player Studio"); int rtl = app_rtl(); float tw = text_width(s, 26, 700, 0), w = 28 + 30 + 14 + tw + 30, h = 60, x = MXR(72, w), y = 52 - 12 * (1 - vis);
  st_glass(x, y, w, h, h / 2, vis, 3); gfx_opacity_push(vis);
  icon_draw("play", rtl ? x + w - 28 - 30 : x + 28, y + 15, 30, WHITE_A(235)); text_draw(s, rtl ? x + 30 : x + 28 + 30 + 14, y + h / 2 - text_line_height(26) / 2.0f, 26, 700, WHITE_A(245), 0, 0, ALIGN_LEFT);
  gfx_opacity_pop(); }

/* ---- the frame and each stop's preview ---- */
/* the still, as the film: off the Picture stop it fills the screen; on it, a 16:9 file whose picture is 2.39 : 1 (its
   cinema bars part of the file), shown whole, a little grown, or grown until the bars are gone */
static void frame_draw(GLuint t, float asp, float a) {
  if (a <= 0.003f) return; float z = PS.zoom.v, bk = PS.bars.v;
  if (!t || asp <= 0) gfx_rect(0, 0, SB_W, SB_H, col_alpha(RGB(0x1c, 0x1a, 0x24), a));
  else { float u0, v0, u1, v1; img_cover_uv(asp, SB_W / SB_H, 0, &u0, &v0, &u1, &v1); float q = (1 - 1 / z) / 2, du = (u1 - u0) * q, dv = (v1 - v0) * q;
    gfx_image(t, 0, 0, SB_W, SB_H, 0, WHITE_A((int)(255 * a)), u0 + du, v0 + dv, u1 - du, v1 - dv); }
  float hb = bk * (SB_H / 2 - (SB_W / 2.39f / 2) * z); if (hb > 0.5f) { gfx_rect(0, 0, SB_W, hb, BLACK_A((int)(255 * a))); gfx_rect(0, SB_H - hb, SB_W, hb, BLACK_A((int)(255 * a))); } }
/* the next-up card and the skip pill stand where the player puts them; left to right the studio's own column is there,
   so they stand just clear of it */
static void prompt_place(float *right, float *bottom) { player_studio_prompt_place(right, bottom); if (!app_rtl() && *right > ST_CX - 44) *right = ST_CX - 44; }
static void next_draw(float a) {
  if (a <= 0.003f) return; double t = app_now() - PS.nextAt; float right, bottom; prompt_place(&right, &bottom);
  static char art0[640]; if (!art0[0]) snprintf(art0, sizeof art0, "%s", demo_art("demo2.bg.webp")); const char *art = pstudio_scene(1) ? pstudio_scene(1) : art0; /* (a scene of the title itself where it has them) */
  NextCardSpec nc = { T("Next episode"), T("Next episode"), "S1 E2", "Paper Moons", "Two rival illustrators share one small studio for a summer, and one very large deadline.", art, PS.cmp.v, -1, 0 };
  if (strcmp(store_get("bingeWatch", "true"), "false") && strcmp(store_get("enableNextVideo", "true"), "false")) { double ct = fmod(t, 13.0); nc.autoK = player_studio_fill((ct - 0.8) / 10); nc.autoLeft = (int)(10 - (ct - 0.8) + 0.999); if (nc.autoLeft > 10) nc.autoLeft = 10; if (nc.autoLeft < 0) nc.autoLeft = 0; } /* (it starts by itself: counting down, as in the player) */
  float in = ease_apply(EASE_OUT, clampf((float)(t / 0.3), 0, 1));
  gfx_opacity_push(a * in); gfx_offset_push(0, 20 * (1 - in)); ui_next_card(right, bottom, 1, &nc, NULL, NULL, NULL, NULL); gfx_offset_pop(); gfx_opacity_pop(); }
/* Skip intro: Auto: the pill comes and the accent fills it, then it skips (the pill goes); Show: the pill lit, waiting
   for OK; Off: nothing comes */
static void skip_draw(float a) {
  if (a <= 0.003f || PS.skipMode <= 0) return; double L = 7.4, t = app_now() - PS.skipAt, lt = PS.skipMode == 1 ? fmod(t, L) : t; float right, bottom; prompt_place(&right, &bottom);
  const char *lb = T("Skip intro"); float w = ui_pill_width(1, lb, "p_skip"), h = ui_pill_height(1), in = ease_apply(EASE_OUT, clampf((float)((lt - 0.35) / 0.3), 0, 1)), out = PS.skipMode == 1 ? clampf((float)((lt - 4.6) / 0.25), 0, 1) : 0;
  float pa = a * in * (1 - out); if (pa <= 0.003f) return;
  gfx_opacity_push(pa); gfx_offset_push(0, 20 * (1 - in));
  if (PS.skipMode == 1) ui_pill(right - w, bottom - h, w, 1, lb, "p_skip", 0, player_studio_fill((lt - 0.8) / 3.6), -1); else ui_pill(right - w, bottom - h, w, 1, lb, "p_skip", 1, -1, -1);
  gfx_offset_pop(); gfx_opacity_pop(); }
void pstudio_draw(void) {
  ps_tick(app_dt()); nHR = 0; if (!pstudio_showing()) return;
  float in = PS.in.v, rk = PS.rk.v; int rtl = app_rtl(), film = PS.film; float asp = 0; GLuint t = 0;
  if (!film) { t = img_get(PS.art, 1280, 720, &asp); if (!t && !PS.artFell && img_failed(PS.art)) { snprintf(PS.art, sizeof PS.art, "%s", demo_art("demo1.bg.webp")); PS.artFell = 1; } /* (it would not load: the app's own) */
    glT = glass_tex(t, asp); if (PS.on && !PS.demo) hit_shield(0, 0, SB_W, SB_H); }
  else { glT = 0; const char *bg = player_studio_art(); if (bg[0] && (PS.cat == C_PICT || PS.sk[C_PICT].v > 0.003f || PS.cat == C_SEEK)) t = img_get(bg, 1280, 720, &asp); } /* (over a film: its backdrop for the Picture stop's film and the sample previews) */
  gfx_opacity_push(in);
  if (!film) { frame_draw(t, asp, 1); gfx_rect(0, 0, SB_W, SB_H, BLACK_A(46)); } /* the still, a touch darker, as the previews read in playback */
  else { gfx_rect(0, 0, SB_W, SB_H, BLACK_A(46)); frame_draw(t, asp, PS.sk[C_PICT].v); } /* the paused film, a touch darker; the Picture stop's film over it */
  player_studio_subs(PS.sk[C_SUBS].v, PS.on && PS.cat == C_SUBS && PS.inCard && PS.sel < SL.n && SL.it[PS.sel].kind == IK_SWITCH);
  player_studio_seek(PS.sk[C_SEEK].v, t, asp);
  next_draw(PS.sk[C_NEXT].v); skip_draw(PS.sk[C_SKIP].v);
  gfx_opacity_pop();
  if (rk > 0.003f) { float slide = (1 - rk) * 40 * (rtl ? -1 : 1); /* in from the edge */
    uint32_t pg = PAGE & 0x00ffffffu, g = pg | ((uint32_t)(0.62f * 255 * rk) << 24); if (rtl) gfx_rrect_h(0, 0, 760, SB_H, 0, g, pg); else gfx_rrect_h(1160, 0, 760, SB_H, 0, pg, g); /* the legibility strip: the one gradient */
    st_capsule(rk); st_rail_draw(rk, slide); st_card_draw(rk, slide); } }
static void ov_draw(void) { if (!dmOn) pstudio_draw(); } /* (the app draws an overlay a while after it closed: never over the demo's state, nor ticking it) */
Screen pstudioScreen = { NULL, NULL, ov_key, ov_tick, ov_draw, NULL, NULL, NULL };

/* ---- the demo: Settings' big picture of it (Settings > Player Studio), the studio itself playing on its own ----
   Drawn into a 960 x 540 picture, then shown in the page. It goes down the rail, a stop every 4.4 s; on each it steps into
   the card and over a few choices, so the frame shows them (a colour, a picture size, the card's size) as the studio
   does. Those choices are only previews, put back as it ends (the page left, a film started): nothing is changed */
static GfxTarget dmT; static int dmBroken, dmOn, dmSel0; static double dmT0;
/* how long the demo rests on each stop, and whether it steps into its card: Skip and Next play their scene once from its
   start (the pill filling, then skipping; the card's countdown), the focus left on the rail so nothing starts it over */
static const double DM_T[NCATS] = { 4.4, 6.0, 4.4, 7.0, 5.4, 0 }; static const int DM_IN[NCATS] = { 1, 1, 1, 0, 0, 0 };
static void demo_end(void) { if (!dmOn) return; dmOn = 0; PS.inCard = 0; tween_set(&PS.in, 0); tween_set(&PS.rk, 0); ps_previews(); }
void pstudio_demo_free(void) { if (dmT.fbo) gfx_target_free(&dmT); if (dmOn && !PS.on) { demo_end(); glass_free(); } }
int pstudio_demo_draw(float x, float y, float w, float h, float r, float a) {
  if (player_open()) { pstudio_demo_free(); return 0; } /* (a film started: its own values, never the demo's) */
  if (PS.on || app_overlay == &pstudioScreen || (!dmOn && pstudio_showing())) return 0; /* (the studio itself is open, or still closing: its own state, never the demo's, until it is gone) */
  if (!dmT.fbo && (dmBroken || !gfx_target_create(&dmT, 960, 540))) { dmBroken = 1; return 0; }
  double now = app_now();
  if (!dmOn) { dmOn = 1; dmT0 = now; PS.film = 0; PS.cat = 0; PS.inCard = 0; PS.sel = 0; PS.openAt = PS.restAt = PS.skipAt = PS.nextAt = now; PS.skipMode = -1; PS.stepItem = -1; PS.arabic = player_studio_arabic();
    tween_set(&PS.ry, 0); tween_set(&PS.cf, 1); SLo.n = 0; PS.layCat = -1; st_build(); tween_set(&PS.ch, SL.h); tween_set(&PS.cy, st_card_y(0, SL.h)); tween_set(&PS.inK, 0); tween_set(&PS.rk, 1); tween_set(&PS.in, 1);
    for (int i = 0; i < NCATS; i++) tween_set(&PS.sk[i], i == 0); tween_set(&PS.zoom, 1); tween_set(&PS.bars, 0); tween_set(&PS.cmp, !strcmp(store_get("nextCard", "large"), "compact") ? 1 : 0); pick_art(); }
  double cyc = 0; for (int i = 0; i < NCATS - 1; i++) cyc += DM_T[i]; /* (Apply left out: nothing to show) */
  double el = fmod(now - dmT0, cyc), ph = el; int c = 0; while (c < NCATS - 2 && ph >= DM_T[c]) { ph -= DM_T[c]; c++; }
  if (c != PS.cat) { PS.inCard = 0; st_set_cat(c); } /* (its scene from its start: st_set_cat) */
  st_build(); int in = DM_IN[c] && ph >= 0.9 && ph < DM_T[c] - 0.5;
  if (in && !PS.inCard) { st_enter_card(-1); dmSel0 = PS.sel; } else if (!in && PS.inCard) PS.inCard = 0;
  if (PS.inCard) { int i = dmSel0, steps = (int)((ph - 0.9) / 0.75); for (int s2 = 0; s2 < steps; s2++) { int j = i; do { j = (j + 1) % (SL.n ? SL.n : 1); } while (j != i && !focusable(&SL.it[j])); i = j; } if (i < SL.n) PS.sel = i; }
  PS.on = 1; PS.demo = 1;
  gfx_target_begin(&dmT, PAGE | 0xff000000u); pstudio_draw(); gfx_target_end();
  PS.on = 0; PS.demo = 0; /* (its previews stay while it plays: put back as it ends, pstudio_demo_free) */
  gfx_image(dmT.tex, x, y, w, h, r, WHITE_A((int)(255 * a)), 0, 1, 1, 0);
  return 1; }
/* development: SB_PSTUDIO_FIT=1: every word of the Player studio in every language measured against the box it is drawn
   in, through the same layout the studio draws (st_layout): the cards' titles, their rows (two lines, a control under its
   words, or smaller words: never under 20 px), the chips, every stepper's every value, Apply's words, the capsule, and
   its row in Settings. Prints each that does not fit, then the count; SB_PSTUDIO_FIT=all prints every measure */
int pstudio_fit_check(const char *assetDir) {
  int bad = 0, n = i18n_lang_count(), all = getenv("SB_PSTUDIO_FIT") && !strcmp(getenv("SB_PSTUDIO_FIT"), "all");
  #define FAIL(...) do { bad++; fprintf(stderr, "[fit] %s: ", lc); fprintf(stderr, __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
  for (int i = -1; i < n; i++) { const char *lc = i < 0 ? "en" : i18n_lang_code(i); if (i >= 0 && !strcmp(lc, "en")) continue; i18n_init(assetDir, lc); float tallest = 0;
    for (int ar = 0; ar < 2; ar++) for (int cat = 0; cat < NCATS; cat++) for (int fx = 0; fx < 3; fx++) { if ((ar || fx) && cat != C_SUBS) continue; PS.arabic = ar; PS.layFix = fx; SLay L; st_layout(&L, cat); /* (fx: the Subtitles card with its switch greyed, pictures or the TV's lines, its line why measured too) */ const char *ttl = T(CAT_NAME[cat]);
      if (!word_fits(ttl, ST_W, 32, 600) || text_wrap_count(ttl, ST_W, 3, 32, 600, 0) > 2) FAIL("the title \"%s\" does not fit in two lines", ttl);
      if (L.h > tallest) tallest = L.h; if (L.h > 1040 - 110) FAIL("the card \"%s\" is %.0f tall (%.0f at most)", ttl, L.h, 1040.0f - 110);
      for (int k = 0; k < L.n; k++) { const SItem *t = &L.it[k]; if (!t->lb) continue; const char *w = T(t->lb);
        if (t->kind == IK_SW) continue;
        if (t->kind == IK_HEAD) { if (!word_fits(w, ST_W, 24, 500) || text_wrap_count(w, ST_W, 3, 24, 500, 0) > 2) FAIL("\"%s\" does not fit over its group", w); continue; }
        if (t->kind == IK_CHIP) { if (t->px < 20 || text_width(w, t->px, 700, 0) > t->w - 12 + 0.5f) FAIL("the chip \"%s\" does not fit (%d px)", w, t->px); continue; }
        if (all) fprintf(stderr, "[fit] %s: \"%s\" %.0f of %.0f px (%d px, %d line%s%s)\n", lc, w, text_width(w, t->px, 500, 0), t->room, t->px, t->nl, t->nl > 1 ? "s" : "", t->stack ? ", its control under it" : "");
        if (t->px < 20) FAIL("\"%s\" only fits its row at %d px", w, t->px);
        else if (t->nl > 1 ? (!word_fits(w, t->room, t->px, 500) || text_wrap_count(w, t->room, 4, t->px, 500, 0) > t->nl) : text_width(w, t->px, 500, 0) > t->room + 0.5f) FAIL("\"%s\" does not fit its row (%.0f px of room)", w, t->room);
        if (t->kind == IK_STEP) { Choices c; choices(t->key, &c); for (int q = 0; q < c.n; q++) { const char *v = ch_word(&c, q); int px = fit_px(v, t->vw, 26, font_wt(t->key, q, 700)); if (px < 20) FAIL("the value \"%s\" of \"%s\" only fits at %d px", v, w, px); } } }
      if (cat == C_APPLY && (!word_fits(T(APPLY_BODY), ST_W, 24, 400) || text_wrap_count(T(APPLY_BODY), ST_W, 6, 24, 400, 0) > 5)) FAIL("Apply's words do not fit in five lines"); }
    PS.arabic = 0;
    if (text_width(T("Player Studio"), 26, 700, 0) + 102 > 900) FAIL("the capsule's \"%s\" is too wide", T("Player Studio"));
    if (text_width(T(PSTUDIO_ROW), 26, 600, 0) > 980 - 48) FAIL("Settings' row \"%s\" is wider than its row", T(PSTUDIO_ROW));
    if (text_wrap_count(T(PSTUDIO_ROW_DS), 980 - 48, 4, 26, 400, 0) > 3) FAIL("Settings' row's words do not fit in three lines");
    if (all) fprintf(stderr, "[fit] %s: the tallest card %.0f\n", lc, tallest); }
  #undef FAIL
  fprintf(stderr, "[fit] player studio: %d word%s do not fit\n", bad, bad == 1 ? "" : "s"); return bad; }
