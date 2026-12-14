/* Generates distinct Stremio Origin Ultimate (Alpha 10.0.0) icons and splash assets
   from the existing pkg/*.png and assets/*.png sources without altering originals. */
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static unsigned char clamp_u8(int v) { return (unsigned char)(v < 0 ? 0 : v > 255 ? 255 : v); }

static void blend_px(unsigned char *p, int r, int g, int b, int a) {
  int sa = p[3];
  int outA = a + sa * (255 - a) / 255;
  if (outA <= 0) { p[0] = p[1] = p[2] = p[3] = 0; return; }
  p[0] = clamp_u8((r * a + p[0] * sa * (255 - a) / 255) / outA);
  p[1] = clamp_u8((g * a + p[1] * sa * (255 - a) / 255) / outA);
  p[2] = clamp_u8((b * a + p[2] * sa * (255 - a) / 255) / outA);
  p[3] = clamp_u8(outA);
}

/* 5x7 crisp bitmap glyphs for 'A','L','P','H','1','0','.' */
static const unsigned char *glyph_rows(char c) {
  static const unsigned char A[7] = {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11};
  static const unsigned char L[7] = {0x10,0x10,0x10,0x10,0x10,0x10,0x1F};
  static const unsigned char P[7] = {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10};
  static const unsigned char H[7] = {0x11,0x11,0x11,0x1F,0x11,0x11,0x11};
  static const unsigned char ZERO[7] = {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E};
  static const unsigned char ONE[7] = {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E};
  static const unsigned char DOT[7] = {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C};
  switch (c) {
    case 'A': return A; case 'L': return L; case 'P': return P; case 'H': return H;
    case '0': return ZERO; case '1': return ONE; case '.': return DOT; default: return NULL;
  }
}

static void draw_glyph(unsigned char *img, int W, int H, int x0, int y0, int sc, char c, int r, int g, int b) {
  const unsigned char *rows = glyph_rows(c);
  if (!rows) return;
  for (int ry = 0; ry < 7; ry++) {
    for (int rx = 0; rx < 5; rx++) {
      if (!((rows[ry] >> (4 - rx)) & 1)) continue;
      for (int dy = 0; dy < sc; dy++) {
        for (int dx = 0; dx < sc; dx++) {
          int px = x0 + rx * sc + dx, py = y0 + ry * sc + dy;
          if (px >= 0 && px < W && py >= 0 && py < H)
            blend_px(&img[(py * W + px) * 4], r, g, b, 255);
        }
      }
    }
  }
}

static void draw_rrect(unsigned char *img, int W, int H, float x, float y, float w, float h, float rad, int r, int g, int b, int a) {
  int ix0 = (int)floorf(x), iy0 = (int)floorf(y), ix1 = (int)ceilf(x + w), iy1 = (int)ceilf(y + h);
  if (ix0 < 0) ix0 = 0; if (iy0 < 0) iy0 = 0; if (ix1 > W) ix1 = W; if (iy1 > H) iy1 = H;
  for (int py = iy0; py < iy1; py++) {
    for (int px = ix0; px < ix1; px++) {
      float cx = fmaxf(x + rad - px, fmaxf(0.0f, px - (x + w - rad)));
      float cy = fmaxf(y + rad - py, fmaxf(0.0f, py - (y + h - rad)));
      float d = sqrtf(cx * cx + cy * cy) - rad;
      if (d <= 0.5f) {
        int aa = d < -0.5f ? a : (int)(a * (0.5f - d));
        if (aa > 0) blend_px(&img[(py * W + px) * 4], r, g, b, aa);
      }
    }
  }
}

static int transform_art(const char *inPath, const char *outPath, int badgeCorner) {
  int w = 0, h = 0, n = 0;
  unsigned char *px = stbi_load(inPath, &w, &h, &n, 4);
  if (!px) { fprintf(stderr, "failed to load %s\n", inPath); return 1; }
  /* Shift violet/blue midtones toward warm amber/crimson Alpha signature while preserving whites & darks */
  for (int i = 0; i < w * h; i++) {
    unsigned char *p = px + i * 4;
    if (p[3] == 0) continue;
    int r = p[0], g = p[1], b = p[2];
    if (b > r + 15 && b > g + 10) {
      int nr = clamp_u8((int)(b * 0.92f + r * 0.25f));
      int ng = clamp_u8((int)(g * 0.72f + b * 0.34f));
      int nb = clamp_u8((int)(r * 0.35f + g * 0.20f + 16));
      p[0] = (unsigned char)nr; p[1] = (unsigned char)ng; p[2] = (unsigned char)nb;
    }
  }
  if (badgeCorner) {
    /* Subtle golden border accent on icons */
    int bw = w >= 256 ? 6 : w >= 128 ? 4 : 3;
    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        if ((x < bw || x >= w - bw || y < bw || y >= h - bw) && px[(y * w + x) * 4 + 3] > 200)
          blend_px(&px[(y * w + x) * 4], 245, 158, 11, 180);
      }
    }
    /* Crisp bottom-right ALPHA pill badge */
    int sc = w >= 400 ? 4 : w >= 250 ? 3 : w >= 120 ? 2 : 1;
    const char *lbl = "ALPHA";
    int len = (int)strlen(lbl);
    int gw = 5 * sc, gp = sc, gh = 7 * sc;
    int tw = len * gw + (len - 1) * gp;
    int pxPad = 3 * sc + 4, pyPad = 2 * sc + 3;
    float bw2 = (float)(tw + pxPad * 2), bh2 = (float)(gh + pyPad * 2);
    float bx = w - bw2 - bw - 2, by = h - bh2 - bw - 2;
    if (badgeCorner == 2) { bx = (w - bw2) * 0.5f; by = h - bh2 - h * 0.08f; } /* Hero bgImage bottom center */
    draw_rrect(px, w, h, bx, by, bw2, bh2, bh2 * 0.45f, 18, 12, 26, 235);
    draw_rrect(px, w, h, bx + 1, by + 1, bw2 - 2, bh2 - 2, bh2 * 0.42f, 245, 158, 11, 245);
    int gx = (int)(bx + pxPad), gy = (int)(by + pyPad);
    for (int i = 0; i < len; i++) {
      draw_glyph(px, w, h, gx + i * (gw + gp), gy, sc, lbl[i], 18, 10, 22);
    }
  }
  int ok = stbi_write_png(outPath, w, h, 4, px, w * 4);
  stbi_image_free(px);
  if (!ok) { fprintf(stderr, "failed to write %s\n", outPath); return 1; }
  fprintf(stderr, "generated %s (%dx%d)\n", outPath, w, h);
  return 0;
}

int main(void) {
  int err = 0;
  err |= transform_art("pkg/icon.png", "pkg/ultimate/icon.png", 1);
  err |= transform_art("pkg/largeIcon.png", "pkg/ultimate/largeIcon.png", 1);
  err |= transform_art("pkg/imageForRecents.png", "pkg/ultimate/imageForRecents.png", 1);
  err |= transform_art("pkg/bgImage.png", "pkg/ultimate/bgImage.png", 2);
  err |= transform_art("assets/icon.png", "assets/ultimate/icon.png", 1);
  err |= transform_art("assets/logo.png", "assets/ultimate/logo.png", 1);
  err |= transform_art("assets/splashicon.png", "assets/ultimate/splashicon.png", 0);
  return err;
}
