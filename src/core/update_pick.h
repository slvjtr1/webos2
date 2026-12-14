/* Pure release selection & comparison shared by core/update.c and isolation tests. */
#ifndef SB_UPDATE_PICK_H
#define SB_UPDATE_PICK_H
#include "cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  char ver[24], tag[48], url[512], sha[72];
  char notes[5][256];
  int nnotes, beta, alphaRev;
} UpdRel;

static inline int upd_ver_cmp(const char *a, const char *b) {
  for (int i = 0; i < 3; i++) {
    long x = a ? strtol(a, NULL, 10) : 0, y = b ? strtol(b, NULL, 10) : 0;
    if (x != y) return x > y ? 1 : -1;
    a = a ? strchr(a, '.') : NULL; if (a) a++;
    b = b ? strchr(b, '.') : NULL; if (b) b++;
  }
  return 0;
}

static inline int upd_parse_alpha_tag(const char *tag, int *maj, int *min, int *pat, int *arev) {
  if (!tag || !*tag) return 0;
  if (*tag == 'v' || *tag == 'V') tag++;
  int x = 0, y = 0, z = 0, used = 0;
  if (sscanf(tag, "%d.%d.%d%n", &x, &y, &z, &used) != 3) return 0;
  const char *rest = tag + used;
  if (strncmp(rest, "-alpha", 6) != 0) return 0;
  rest += 6;
  int rv = 0;
  if (*rest == 0) rv = 0;
  else if (*rest == '.') {
    rest++;
    if (!*rest) return 0;
    for (const char *p = rest; *p; p++) {
      if (*p < '0' || *p > '9') return 0;
      rv = rv * 10 + (*p - '0');
    }
  } else return 0;
  *maj = x; *min = y; *pat = z; *arev = rv;
  return 1;
}

static inline int upd_cmp_rel4(int x1, int y1, int z1, int a1, int x2, int y2, int z2, int a2) {
  if (x1 != x2) return x1 > x2 ? 1 : -1;
  if (y1 != y2) return y1 > y2 ? 1 : -1;
  if (z1 != z2) return z1 > z2 ? 1 : -1;
  if (a1 != a2) return a1 > a2 ? 1 : -1;
  return 0;
}

static inline int upd_is_hex64(const char *s) {
  for (int i = 0; i < 64; i++)
    if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f'))) return 0;
  return !s[64];
}

static inline int upd_ws(const char *s) {
  return *s == ' ' || *s == '\t' || *s == '\v' || *s == '\f' || *s == '\r' ? 1
    : !strncmp(s, "\xc2\xa0", 2) ? 2 : 0;
}

static inline int upd_notes_from(const char *md, char out[5][256]) {
  int n = 0; if (!md) return 0;
  for (const char *l = md; *l && n < 5;) {
    const char *e = strchr(l, '\n'); size_t len = e ? (size_t)(e - l) : strlen(l);
    if (len && l[len - 1] == '\r') len--;
    char line[1024]; if (len >= sizeof line) len = sizeof line - 1;
    memcpy(line, l, len); line[len] = 0;
    l = e ? e + 1 : l + strlen(l);
    char *p = line; int k; while ((k = upd_ws(p))) p += k;
    if (*p == '-' || *p == '*') p++;
    else if (!strncmp(p, "\xe2\x80\xa2", 3)) p += 3;
    else continue;
    int nsp = 0; while ((k = upd_ws(p))) { p += k; nsp++; } if (!nsp) continue;
    if (!*p && nsp < 2) continue;
    char t[1024]; size_t o = 0;
    for (const char *q = p; *q && o + 1 < sizeof t;) {
      if (!strncmp(q, "**", 2) || !strncmp(q, "__", 2)) { q += 2; continue; }
      if (*q == '`') { q++; continue; }
      t[o++] = *q++;
    }
    t[o] = 0;
    char u[1024]; o = 0;
    for (const char *q = t; *q && o + 1 < sizeof u;) {
      if (*q == '[') {
        const char *c = q + 1; while (*c && *c != ']') c++;
        if (*c == ']' && c > q + 1 && c[1] == '(') {
          const char *d = c + 2; while (*d && *d != ')') d++;
          if (*d == ')') {
            size_t m = (size_t)(c - q - 1);
            if (o + m >= sizeof u) m = sizeof u - 1 - o;
            memcpy(u + o, q + 1, m); o += m; q = d + 1; continue;
          }
        }
      }
      u[o++] = *q++;
    }
    u[o] = 0;
    char *s = u; while ((k = upd_ws(s))) s += k;
    size_t sl = strlen(s);
    while (sl && (s[sl - 1] == ' ' || s[sl - 1] == '\t' || s[sl - 1] == '\r')) s[--sl] = 0;
    snprintf(out[n++], 256, "%s", s);
  }
  return n;
}

static inline int upd_is_newer(const UpdRel *cand, const char *curVer, int curAlphaRev, int strictAlpha) {
  if (!cand || !cand->ver[0] || !curVer || !curVer[0]) return 0;
  if (!strictAlpha) return upd_ver_cmp(cand->ver, curVer) > 0;
  int bx = 0, by = 0, bz = 0, ba = 0, cx = 0, cy = 0, cz = 0;
  if (sscanf(curVer, "%d.%d.%d", &cx, &cy, &cz) != 3) return 0;
  if (upd_parse_alpha_tag(cand->tag, &bx, &by, &bz, &ba))
    return upd_cmp_rel4(bx, by, bz, ba, cx, cy, cz, curAlphaRev) > 0;
  return upd_ver_cmp(cand->ver, curVer) > 0 && cand->alphaRev > 0;
}

static inline UpdRel upd_pick_release(cJSON *list, const char *appId, int beta, int strictAlpha) {
  UpdRel best = {0};
  int has = 0, bestX = 0, bestY = 0, bestZ = 0, bestA = -1;
  cJSON *r, *a;
  char pre[128]; snprintf(pre, sizeof pre, "%s_", appId);
  size_t pl = strlen(pre);
  cJSON *arr = cJSON_IsArray(list) ? list : NULL;
  cJSON_ArrayForEach(r, arr) {
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "draft")) ||
        !cJSON_IsBool(cJSON_GetObjectItemCaseSensitive(r, "prerelease"))) continue;
    int preview = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(r, "prerelease"));
    const char *tagStr = ""; int tx = 0, ty = 0, tz = 0, ta = 0;
    if (strictAlpha) {
      if (!preview) continue;
      cJSON *tn = cJSON_GetObjectItemCaseSensitive(r, "tag_name");
      if (!cJSON_IsString(tn) || !upd_parse_alpha_tag(tn->valuestring, &tx, &ty, &tz, &ta)) continue;
      tagStr = tn->valuestring;
    } else {
      if (preview && !beta) continue;
    }
    cJSON_ArrayForEach(a, cJSON_GetObjectItemCaseSensitive(r, "assets")) {
      cJSON *nm = cJSON_GetObjectItemCaseSensitive(a, "name");
      cJSON *dg = cJSON_GetObjectItemCaseSensitive(a, "digest");
      cJSON *du = cJSON_GetObjectItemCaseSensitive(a, "browser_download_url");
      if (!cJSON_IsString(nm) || !cJSON_IsString(dg) || !cJSON_IsString(du)) continue;
      const char *n = nm->valuestring; int x, y, z, used = 0;
      if (strncmp(n, pre, pl) || sscanf(n + pl, "%d.%d.%d%n", &x, &y, &z, &used) != 3 ||
          strcmp(n + pl + used, "_arm.ipk")) continue;
      {
        const char *q = n + pl;
        for (int i = 0; i < used; i++)
          if (!((q[i] >= '0' && q[i] <= '9') || q[i] == '.')) used = -1;
        if (used < 0) continue;
      }
      if (strncmp(dg->valuestring, "sha256:", 7) || !upd_is_hex64(dg->valuestring + 7)) continue;
      char ver[24]; snprintf(ver, sizeof ver, "%.*s", used, n + pl);
      if (strictAlpha) {
        if (x != tx || y != ty || z != tz) continue;
        int cmp = has ? upd_cmp_rel4(x, y, z, ta, bestX, bestY, bestZ, bestA) : 1;
        if (has && cmp <= 0) continue;
        bestX = x; bestY = y; bestZ = z; bestA = ta;
      } else {
        int cmp = upd_ver_cmp(ver, best.ver);
        if (has && (cmp < 0 || (!cmp && (preview || !best.beta)))) continue;
      }
      memset(&best, 0, sizeof best);
      has = 1; best.beta = preview; best.alphaRev = ta;
      snprintf(best.tag, sizeof best.tag, "%s", tagStr);
      snprintf(best.ver, sizeof best.ver, "%s", ver);
      snprintf(best.url, sizeof best.url, "%s", du->valuestring);
      snprintf(best.sha, sizeof best.sha, "%s", dg->valuestring + 7);
      cJSON *b = cJSON_GetObjectItemCaseSensitive(r, "body");
      best.nnotes = upd_notes_from(cJSON_IsString(b) ? b->valuestring : NULL, best.notes);
    }
  }
  return best;
}
#endif
