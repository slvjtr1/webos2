/* First-run experimental Alpha warning gate (Ultimate Alpha 10.0.0).
   Shown before using the app for the first time with explicit Continue and Exit choices. */
#include "screens/alpha_warn.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/keys.h"
#include "core/hit.h"
#include "core/store.h"
#include "core/anim.h"
#include "ui/gfx.h"
#include "ui/text.h"
#include "ui/glass.h"
#include "ui/icon.h"
#include "ui/orbs.h"
#include "ui/sound.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef SB_ALPHA_TAG
#define SB_ALPHA_TAG "10.0.0-alpha.1"
#endif

static const char *WARN_AR =
  "\xd9\x86\xd8\xb3\xd8\xae\xd8\xa9 Alpha \xd8\xaa\xd8\xac\xd8\xb1\xd9\x8a\xd8\xa8\xd9\x8a\xd8\xa9 \xd9\x85\xd8\xa8\xd9\x83\xd8\xb1\xd8\xa9 \xd9\x84\xd9\x84\xd8\xa7\xd8\xae\xd8\xaa\xd8\xa8\xd8\xa7\xd8\xb1 \xd9\x81\xd9\x82\xd8\xb7. \xd9\x84\xd8\xa7 \xd9\x86\xd9\x86\xd8\xb5\xd8\xad \xd8\xad\xd8\xa7\xd9\x84\xd9\x8a\xd9\x8b\xd8\xa7 \xd8\xa8\xd8\xaa\xd9\x86\xd8\xb2\xd9\x8a\xd9\x84\xd9\x87\xd8\xa7 \xd9\x84\xd8\xa7\xd8\xb3\xd8\xaa\xd8\xae\xd8\xaf\xd8\xa7\xd9\x85\xd9\x87\xd8\xa7 \xd9\x83\xd8\xaa\xd8\xb7\xd8\xa8\xd9\x8a\xd9\x82\xd9\x83 \xd8\xa7\xd9\x84\xd8\xa3\xd8\xb3\xd8\xa7\xd8\xb3\xd9\x8a. \xd9\x82\xd8\xaf \xd8\xaa\xd9\x88\xd8\xa7\xd8\xac\xd9\x87 \xd8\xa3\xd8\xb9\xd8\xb7\xd8\xa7\xd9\x84\xd9\x8b\xd8\xa7 \xd8\xa3\xd9\x88 \xd9\x85\xd8\xb4\xd8\xa7\xd9\x83\xd9\x84 \xd9\x81\xd9\x8a \xd8\xa7\xd9\x84\xd8\xaa\xd8\xb4\xd8\xba\xd9\x8a\xd9\x84. \xd8\xa7\xd8\xad\xd8\xaa\xd9\x81\xd8\xb8 \xd8\xa8\xd9\x86\xd8\xb3\xd8\xae\xd8\xaa\xd9\x83 \xd8\xa7\xd9\x84\xd8\xad\xd8\xa7\xd9\x84\xd9\x8a\xd8\xa9 \xd9\x85\xd9\x86 Stremio Origin.";

static const char *WARN_EN =
  "Highly Experimental Alpha \xe2\x80\x94 Testing only. We strongly advise against installing this version as your primary streaming app at this time. Crashes and playback issues may occur. Keep your existing Stremio Origin installation.";

static struct { int open, closing, btn; double openAt, closeAt; Tween in; Nudge nudge; Orbs co; } A;
static SGlass glass;
static Screen card;

const char *alpha_warn_ar_text(void) { return WARN_AR; }
const char *alpha_warn_en_text(void) { return WARN_EN; }
const char *alpha_warn_cloud_note(void) {
  return app_rtl()
    ? "\xd8\xa7\xd9\x84\xd8\xaa\xd8\xb7\xd8\xa8\xd9\x8a\xd9\x82 \xd9\x88\xd8\xa7\xd9\x84\xd9\x85\xd8\xb9\xd8\xb1\xd9\x91\xd9\x81 \xd9\x88\xd8\xa7\xd9\x84\xd8\xa8\xd9\x8a\xd8\xa7\xd9\x86\xd8\xa7\xd8\xaa \xd8\xa7\xd9\x84\xd9\x85\xd8\xad\xd9\x84\xd9\x8a\xd8\xa9 \xd9\x85\xd8\xb9\xd8\xb2\xd9\x88\xd9\x84\xd8\xa9 \xd8\xaa\xd9\x85\xd8\xa7\xd9\x85\xd9\x8b\xd8\xa7\xd8\x8c \xd9\x84\xd9\x83\xd9\x86 \xd8\xaa\xd8\xb3\xd8\xac\xd9\x8a\xd9\x84 \xd8\xa7\xd9\x84\xd8\xaf\xd8\xae\xd9\x88\xd9\x84 \xd8\xa8\xd9\x86\xd9\x81\xd8\xb3 \xd8\xad\xd8\xb3\xd8\xa7\xd8\xa8 Stremio \xd9\x82\xd8\xaf \xd9\x8a\xd8\xb2\xd8\xa7\xd9\x85\xd9\x86 \xd8\xa8\xd8\xb9\xd8\xb6 \xd8\xa7\xd9\x84\xd8\xa8\xd9\x8a\xd8\xa7\xd9\x86\xd8\xa7\xd8\xaa \xd8\xb9\xd8\xa8\xd8\xb1 \xd8\xa7\xd9\x84\xd8\xae\xd8\xaf\xd9\x85\xd8\xa9 \xd8\xa7\xd9\x84\xd8\xb3\xd8\xad\xd8\xa7\xd8\xa8\xd9\x8a\xd8\xa9."
    : "Local ID, storage, and cache are completely isolated. Signing in with the same Stremio account may still sync cloud library and settings.";
}

int alpha_warn_accepted(void) {
#ifdef SB_ULTIMATE
  if (getenv("SB_ALPHA_WARN_SKIP")) return 1;
  return !strcmp(store_get("alphaWarnAck", ""), SB_ALPHA_TAG);
#else
  return 1;
#endif
}

int alpha_warn_open(void) { return A.open; }

static void close_accept(void) {
  store_set("alphaWarnAck", SB_ALPHA_TAG);
  store_flush();
  A.closing = 1;
  A.closeAt = app_now();
  tween_to(&A.in, 0, 0.25f, EASE_CSS_EASE);
}

static void finish(void) {
  A.open = A.closing = 0;
  if (app_overlay == &card) app_overlay = NULL;
  sglass_free(&glass);
}

static void hit_cont(int i, int b) { (void)i; (void)b; close_accept(); }
static void hit_exit(int i, int b) { (void)i; (void)b; app_quit(); }
static void focus_btn(int i, int b) { (void)b; A.btn = i; }

static int key(int k) {
  if (A.closing) return 1;
  if (k == K_BACK) { app_quit(); return 1; }
  if (k == K_LEFT || k == K_UP) { A.btn = app_rtl() ? 1 : 0; sound_focus(); return 1; }
  if (k == K_RIGHT || k == K_DOWN) { A.btn = app_rtl() ? 0 : 1; sound_focus(); return 1; }
  if (k == K_OK) { if (A.btn == 0) close_accept(); else app_quit(); return 1; }
  nudge_start(&A.nudge, k);
  return 1;
}

static void tick(float dt) {
  tween_tick(&A.in, dt);
  nudge_tick(&A.nudge, dt);
  sglass_tick(&glass, dt);
  orbs_step(&A.co, dt, 0, A.closing ? 1.6f : 1 + (1 - A.in.v) * 0.8f, 2.4f);
  if (A.closing && app_now() - A.closeAt > 0.28) finish();
}

static void draw(void) {
  if (!A.open) return;
  float a = ease_apply(EASE_OUT, A.in.v);
  int rtl = app_rtl();
  const float CW = 1380.0f, CH = 680.0f;
  gfx_opacity_push(a);
  sglass_draw(&glass, 0, 0, SB_W, SB_H, 0);
  gfx_rect(0, 0, SB_W, SB_H, col_alpha(PAGE, 0.90f));
  orbs_draw_col(&A.co, 0.9f, 0xf59e0b, 0xe11d48);
  gfx_opacity_pop();

  float x = SB_W / 2 - CW / 2, y = SB_H / 2 - CH / 2, sc = 0.96f + 0.04f * a;
  gfx_opacity_push(a);
  gfx_scale_push(sc, sc, SB_W / 2, SB_H / 2);
  gfx_shadow(x, y + 24, CW, CH, 38, 60, BLACK_A(135));
  gfx_rrect(x, y, CW, CH, 38, RGBA(26, 20, 34, 240));
  gfx_ring(x, y, CW, CH, 38, 1.8f, RGBA(245, 158, 11, 145));

  float pad = 80, ty = y + 54, tw = CW - 2 * pad;
  /* Alpha badge + title */
  const char *bdg = "ULTIMATE ALPHA 10.0.0";
  float bw = 36 + text_width(bdg, 20, 800, 1.2f), bh = 38;
  float bx = rtl ? x + CW - pad - bw : x + pad;
  gfx_rrect(bx, ty, bw, bh, bh / 2, RGB(0xf5, 0x9e, 0x0b));
  text_draw(bdg, bx + bw / 2, ty + bh / 2 - text_line_height(20) / 2.0f, 20, 800, RGB(18, 12, 24), 1.2f, 0, ALIGN_CENTER);
  ty += bh + 22;

  const char *title = rtl
    ? "\xd8\xaa\xd8\xad\xd8\xb0\xd9\x8a\xd8\xb1 \xd8\xaa\xd8\xac\xd8\xb1\xd9\x8a\xd8\xa8\xd9\x8a \xe2\x80\x94 Stremio Origin Ultimate"
    : "Experimental Alpha Warning \xe2\x80\x94 Stremio Origin Ultimate";
  text_draw(title, rtl ? x + CW - pad : x + pad, ty, 38, 800, WHITE_A(255), -0.4f, tw, rtl ? ALIGN_RIGHT : ALIGN_LEFT);
  ty += text_line_height(38) + 26;

  /* Always render both languages cleanly: active UI language first, then secondary */
  const char *p1 = rtl ? WARN_AR : WARN_EN;
  const char *p2 = rtl ? WARN_EN : WARN_AR;
  int a1 = rtl ? ALIGN_RIGHT : ALIGN_LEFT;
  int a2 = rtl ? ALIGN_LEFT : ALIGN_RIGHT;
  float x1 = rtl ? x + CW - pad : x + pad;
  float x2 = rtl ? x + pad : x + CW - pad;

  int n1 = text_wrap_count(p1, tw, 4, 26, 600, 0); if (n1 < 1) n1 = 1;
  gfx_rrect(x + pad - 20, ty - 14, tw + 40, n1 * 38.0f + 28, 18, RGBA(245, 158, 11, 22));
  gfx_ring(x + pad - 20, ty - 14, tw + 40, n1 * 38.0f + 28, 18, 1, RGBA(245, 158, 11, 80));
  text_draw_wrapped(p1, x1, ty, tw, 4, 26, 600, WHITE_A(245), 0, a1, 38.0f);
  ty += n1 * 38.0f + 28;

  int n2 = text_wrap_count(p2, tw, 4, 23, 500, 0); if (n2 < 1) n2 = 1;
  text_draw_wrapped(p2, x2, ty, tw, 4, 23, 500, WHITE_A(195), 0, a2, 34.0f);
  ty += n2 * 34.0f + 20;

  text_draw_wrapped(alpha_warn_cloud_note(), x1, ty, tw, 2, 20, 400, WHITE_A(155), 0, a1, 28.0f);

  /* Buttons at footer */
  float by = y + CH - 104, btnW = 300, btnH = 62, gap = 28;
  float totalW = btnW * 2 + gap, startX = SB_W / 2 - totalW / 2;
  float cX = rtl ? startX + btnW + gap : startX;
  float eX = rtl ? startX : startX + btnW + gap;
  const char *cLb = rtl ? "\xd9\x85\xd8\xaa\xd8\xa7\xd8\xa8\xd8\xb9\xd8\xa9 (\xd9\x84\xd9\x84\xd8\xa7\xd8\xae\xd8\xaa\xd8\xa8\xd8\xa7\xd8\xb1)" : "Continue (Testing)";
  const char *eLb = rtl ? "\xd8\xae\xd8\xb1\xd9\x88\xd8\xac" : "Exit App";

  int f0 = A.btn == 0, f1 = A.btn == 1;
  gfx_rrect(cX, by, btnW, btnH, 16, f0 ? RGB(0xf5, 0x9e, 0x0b) : WHITE_A(22));
  if (f0) gfx_ring(cX - 2, by - 2, btnW + 4, btnH + 4, 18, 2, WHITE_A(220));
  text_draw(cLb, cX + btnW / 2, by + btnH / 2 - text_line_height(24) / 2.0f, 24, 700, f0 ? RGB(18, 12, 24) : WHITE_A(225), 0, btnW - 24, ALIGN_CENTER);
  hit_add(cX, by, btnW, btnH, focus_btn, hit_cont, 0, 0);

  gfx_rrect(eX, by, btnW, btnH, 16, f1 ? RGB(0xe1, 0x1d, 0x48) : WHITE_A(22));
  if (f1) gfx_ring(eX - 2, by - 2, btnW + 4, btnH + 4, 18, 2, WHITE_A(220));
  text_draw(eLb, eX + btnW / 2, by + btnH / 2 - text_line_height(24) / 2.0f, 24, 700, WHITE_A(245), 0, btnW - 24, ALIGN_CENTER);
  hit_add(eX, by, btnW, btnH, focus_btn, hit_exit, 1, 0);

  gfx_scale_pop();
  gfx_opacity_pop();
}

static Screen card = { NULL, NULL, key, tick, draw, NULL, NULL, NULL };

void alpha_warn_tick(void) {
#ifdef SB_ULTIMATE
  if (A.open || alpha_warn_accepted()) return;
  if (!app_splash_done || app_overlay) return;
  A.open = 1;
  A.closing = 0;
  A.btn = 0;
  A.openAt = app_now();
  tween_set(&A.in, 0);
  tween_to(&A.in, 1, 0.35f, EASE_OUT);
  orbs_place(&A.co, 0, 1.8f);
  sglass_bake(&glass, 0, 0, SB_W, SB_H);
  app_overlay = &card;
  fprintf(stderr, "[alpha] showing first-run experimental warning (%s)\n", SB_ALPHA_TAG);
#endif
}
