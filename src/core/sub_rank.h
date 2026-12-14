#ifndef SB_SUB_RANK_H
#define SB_SUB_RANK_H
#include "core/stremio.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
/* the file's name in words: lower case, letters and digits; the usual containers and languages left out */
static int name_words(const char *s, char w[][24], int max) {
  static const char *skip[] = { "mkv", "mp4", "avi", "srt", "sub", "ass", "ssa", "vtt", "www", "com", "org", "eng", "english", "en", "the", "and", NULL };
  int n = 0; char cur[24]; int l = 0;
  for (const char *p = s;; p++) { unsigned char c = (unsigned char)*p; int al = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (al) { if (l < 23) cur[l++] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); continue; }
    if (l >= 2 || (l == 1 && cur[0] >= '0' && cur[0] <= '9')) { cur[l] = 0; int sk = 0; for (int k = 0; skip[k]; k++) if (!strcmp(skip[k], cur)) sk = 1;
      for (int k = 0; k < n && !sk; k++) if (!strcmp(w[k], cur)) sk = 1;
      if (!sk && n < max) snprintf(w[n++], 24, "%s", cur); }
    l = 0; if (!c) break; }
  return n;
}
static int ep_tag(char w[][24], int n, int *se, int *ep) {
  for (int i = 0; i < n; i++) {
    if (sscanf(w[i], "s%4de%4d", se, ep) == 2) return 1;
    if (i+1 < n && sscanf(w[i], "s%4d", se) == 1 && sscanf(w[i+1], "e%4d", ep) == 1) return 1;
  }
  return 0;
}
static int has_cd(char w[][24], int n) { for (int i = 0; i < n; i++) if ((w[i][0] == 'c' && w[i][1] == 'd' && w[i][2] >= '1' && w[i][2] <= '9' && !w[i][3])) return 1; return 0; }
/* how well a subtitle's file name matches the stream's: the share of the stream's words it has, its release group
   counting extra; another episode or one disc of several: no match */
static float release_score(const char *file, const char *rel) {
  if (!file[0] || !rel[0]) return 0;
  char a[48][24], b[48][24]; int na = name_words(file, a, 48), nb = name_words(rel, b, 48); if (!na || !nb) return 0;
  int s1, e1, s2, e2; if (ep_tag(a, na, &s1, &e1) && ep_tag(b, nb, &s2, &e2) && (s1 != s2 || e1 != e2)) return -1;
  if (has_cd(b, nb) && !has_cd(a, na)) return -1;
  int common = 0; for (int i = 0; i < na; i++) for (int k = 0; k < nb; k++) if (!strcmp(a[i], b[k])) { common++; break; }
  const char *dash = strrchr(file, '-'); float bonus = 0;
  if (dash) { char g[2][24]; if (name_words(dash + 1, g, 2) >= 1) for (int k = 0; k < nb; k++) if (!strcmp(g[0], b[k])) bonus = .25f; }
  float sc = (float)common / na + bonus; return sc > 1 ? 1 : sc;
}
/* the kind of release a name says: 1 Blu-ray, 2 web, 3 DVD, 4 a recording in the cinema (CAM, TS, screener), 0 unknown */
static int rel_kind(const char *name) {
  char w[48][24]; int n = name_words(name, w, 48), k = 0;
  for (int i = 0; i < n; i++) { const char *x = w[i];
    if (!strcmp(x, "cam") || !strcmp(x, "hdcam") || !strcmp(x, "camrip") || !strcmp(x, "ts") || !strcmp(x, "hdts") || !strcmp(x, "telesync") || !strcmp(x, "tc") || !strcmp(x, "telecine") || !strcmp(x, "scr") || !strcmp(x, "dvdscr") || !strcmp(x, "screener") || !strcmp(x, "r5")) return 4;
    if (!k && (!strcmp(x, "bluray") || !strcmp(x, "bdrip") || !strcmp(x, "brrip") || !strcmp(x, "bdremux") || !strcmp(x, "remux") || !strcmp(x, "bd") || !strcmp(x, "uhd"))) k = 1;
    if (!k && (!strcmp(x, "web") || !strcmp(x, "webrip") || !strcmp(x, "webdl") || !strcmp(x, "amzn") || !strcmp(x, "nf") || !strcmp(x, "dsnp") || !strcmp(x, "hmax") || !strcmp(x, "atvp"))) k = 2;
    if (!k && (!strcmp(x, "dvdrip") || !strcmp(x, "dvd") || !strcmp(x, "dvd5") || !strcmp(x, "dvd9"))) k = 3; }
  return k;
}

static inline float name_score(const char *file, const char *rel) {
  float score = release_score(file, rel);
  return score < 0 ? 0 : score;
}
static inline int sub_is_commentary(const char *s) {
  if (!s || !*s) return 0;
  char w[48][24]; int n = name_words(s, w, 48);
  for (int i = 0; i < n; i++) {
    if (!strcmp(w[i], "commentary") || !strcmp(w[i], "comm") ||
        !strcmp(w[i], "director") || !strcmp(w[i], "directors") ||
        !strcmp(w[i], "descriptive")) return 1;
  }
  return 0;
}
/* Input is already filtered to the requested language. A file match is
   evidence of the release, never a claim that timing was verified. */
static inline int sub_rank(const SubEntry *e, const char *file, double fps,
                           int preferred, int variant, int forcedOnly) {
  if (!e->url[0] || (forcedOnly && !e->forced)) return -1;
  const char *rel = e->rel[0] ? e->rel : e->label;
  if (sub_is_commentary(e->rel) || sub_is_commentary(e->label)) {
    if (!sub_is_commentary(file)) return -1;
  }
  float confidence = release_score(file, rel);
  if (confidence < 0) return -1;
  int source = rel_kind(file), sub = rel_kind(rel);
  if (sub == 4 && source != 4) return -1;
  int score = 100 + (int)(confidence * 90) + preferred * 45 + variant * 30;
  if (e->hm) score += 300;
  else if (e->from == SUB_STREAM) score += 145;
  if (fps > 0 && e->fps > 0) score += fabs(e->fps / fps - 1) < .002 ? 35 : -45;
  if (source && sub) score += source == sub ? 25 : -25;
  if (!e->forced) score += 600;
  return score;
}
#endif
