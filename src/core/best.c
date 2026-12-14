/* The best stream for this TV: Settings > Playback > "Play the best stream automatically". Play starts,
   without the list, the stream that suits this TV and this connection. What the TV can show and decode is
   asked once (its panel, HDR / Dolby Vision, the codecs its media engine takes), the connection is measured
   in the background when stale or on request. Each stream is read from its own text: resolution, HDR, audio,
   source, size (with the running time: its bitrate), seeds. Debrid files are taken at the best quality the
   TV and the line carry, torrents need live peers. The scoring is the web app's, number for number. */
#include "core/best.h"
#include "core/i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <math.h>
#ifndef SB_BEST_PURE
#include "core/app.h"
#include "core/link_probe.h"
#include "core/json.h"
#include "core/net.h"
#include "core/store.h"
#include "platform/plat.h"
#include <pthread.h>
#include <time.h>
#include <SDL2/SDL.h>
#endif

/* ---- reading the text ----------------------------------------------------------------------------- */
/* \b as the web reads it: letters, digits and _ are word characters, everything else (UTF-8 bytes included) is not */
static int wch(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
static int is_dig(unsigned char c) { return c >= '0' && c <= '9'; }
static int word_at(const char *s, const char *p, size_t n, int before, int after) { return (!before || p == s || !wch((unsigned char)p[-1])) && (!after || !wch((unsigned char)p[n])); }
static int find_w(const char *s, const char *w, int before, int after) { size_t n = strlen(w); for (const char *p = s; (p = strstr(p, w)); p++) if (word_at(s, p, n, before, after)) return 1; return 0; }
static int has_word(const char *s, const char *w) { return find_w(s, w, 1, 1); }
static void lower(const char *s, char *out, size_t cap) { size_t i = 0; for (; s[i] && i + 1 < cap; i++) { unsigned char c = (unsigned char)s[i]; out[i] = (char)(c >= 'A' && c <= 'Z' ? c + 32 : c); } out[i] = 0; }
static void blank(char *s, const char *set) { for (; *s; s++) if (strchr(set, *s)) *s = ' '; }
/* after p: an optional space, then an optional dash (the web's " ?-?") */
static const char *opt_sp_dash(const char *p) { if (*p == ' ') p++; if (*p == '-') p++; return p; }

/* JavaScript's \s, in UTF-8: the length of the space at p, 0 when none */
static int js_space(const unsigned char *p) {
  if (*p == ' ' || (*p >= 9 && *p <= 13)) return 1;
  if (p[0] == 0xc2 && p[1] == 0xa0) return 2;
  if (p[0] == 0xe1 && p[1] == 0x9a && p[2] == 0x80) return 3;
  if (p[0] == 0xe2 && p[1] == 0x80 && ((p[2] >= 0x80 && p[2] <= 0x8a) || p[2] == 0xa8 || p[2] == 0xa9 || p[2] == 0xaf)) return 3;
  if (p[0] == 0xe2 && p[1] == 0x81 && p[2] == 0x9f) return 3;
  if (p[0] == 0xe3 && p[1] == 0x80 && p[2] == 0x80) return 3;
  if (p[0] == 0xef && p[1] == 0xbb && p[2] == 0xbf) return 3;
  return 0;
}
/* everything the addon says about a stream, as the web joins it: spaces folded, at most 600 UTF-16 units */
void best_stream_info(const Stream *s, char *out, size_t cap) {
  char raw[1200]; snprintf(raw, sizeof raw, "%s %s %s", s->name[0] ? s->name : s->addon, s->title, s->filename);
  size_t o = 0; int units = 0, sp = 0; const unsigned char *p = (const unsigned char *)raw;
  while (*p == ' ' || js_space(p)) p += js_space(p);
  while (*p && o + 5 < cap) {
    int k = js_space(p); if (k) { sp = 1; p += k; continue; }
    if (sp) { if (units >= 600) break; out[o++] = ' '; units++; sp = 0; }
    int len = *p < 0x80 ? 1 : *p >= 0xf0 ? 4 : *p >= 0xe0 ? 3 : *p >= 0xc0 ? 2 : 1, u = len == 4 ? 2 : 1;
    if (units + u > 600) break;
    for (int i = 0; i < len && p[i]; i++) out[o++] = (char)p[i];
    p += len; units += u;
  }
  out[o] = 0;
}

const char *best_res_of(const char *label) {
  char s[2048]; lower(label, s, sizeof s);
  if (strstr(s, "4320p") || has_word(s, "8k")) return "8K";
  if (strstr(s, "2160p") || has_word(s, "4k") || has_word(s, "uhd")) return "4K";
  if (strstr(s, "1440p") || has_word(s, "2k")) return "1440p";
  if (strstr(s, "1080p") || has_word(s, "fhd")) return "1080p";
  if (strstr(s, "720p")) return "720p";
  if (strstr(s, "576p") || strstr(s, "480p") || has_word(s, "sd")) return "SD";
  return "";
}
void best_hdr_of(const char *label, char *out, size_t cap) {
  char s[2048]; lower(label, s, sizeof s); blank(s, "._");
  int dv = has_word(s, "dv") || has_word(s, "dovi") || has_word(s, "dolby vision") || has_word(s, "dolbyvision");
  const char *h = (strstr(s, "hdr10+") || strstr(s, "hdr10 +") || strstr(s, "hdr10plus") || strstr(s, "hdr10 plus") || find_w(s, "hdr10p", 0, 1)) ? "HDR10+"
    : has_word(s, "hdr10") ? "HDR10" : (has_word(s, "hdr") && !dv) ? "HDR" : has_word(s, "hlg") ? "HLG" : "";
  snprintf(out, cap, "%s%s%s", dv ? "DV" : "", dv && *h ? " · " : "", h);
}
/* "dts", the web's " ?-?", then what must follow (and a word end after it when asked) */
static int dts_then(const char *s, const char *tail, int end) {
  size_t n = strlen(tail);
  for (const char *p = s; (p = strstr(p, "dts")); p++) { const char *q = opt_sp_dash(p + 3); if (!strncmp(q, tail, n) && (!end || !wch((unsigned char)q[n]))) return 1; }
  return 0;
}
static int dts_hd_ma(const char *s) {
  for (const char *p = s; (p = strstr(p, "dts")); p++) { const char *q = opt_sp_dash(p + 3); if (!strncmp(q, "hd", 2) && !strncmp(opt_sp_dash(q + 2), "ma", 2)) return 1; }
  return 0;
}
/* "dd" / "aac" then " ?[257] ?[01]" (5.1 written as 5 1, 51...), with the web's word ends when asked */
static int codec_ch(const char *s, const char *w, int bounds) {
  size_t n = strlen(w);
  for (const char *p = s; (p = strstr(p, w)); p++) {
    if (bounds && p > s && wch((unsigned char)p[-1])) continue;
    const char *q = p + n; if (*q == ' ') q++; if (*q != '2' && *q != '5' && *q != '7') continue; q++; if (*q == ' ') q++; if (*q != '0' && *q != '1') continue; q++;
    if (!bounds || !wch((unsigned char)*q)) return 1;
  }
  return 0;
}
void best_audio_of(const char *label, char *out, size_t cap) {
  char s[2048]; lower(label, s, sizeof s); blank(s, "._");
  const char *au = "";
  if (strstr(s, "truehd")) au = "TrueHD"; else if (dts_then(s, "x", 1)) au = "DTS:X"; else if (dts_hd_ma(s) || dts_then(s, "ma", 1)) au = "DTS-HD MA";
  else if (dts_then(s, "hd", 0)) au = "DTS-HD"; else if (has_word(s, "dts")) au = "DTS";
  else if (find_w(s, "ddp", 1, 0) || strstr(s, "dd+") || strstr(s, "eac3") || strstr(s, "e-ac3") || strstr(s, "eac-3") || strstr(s, "e-ac-3") || strstr(s, "dolby digital plus")) au = "EAC3";
  else if (has_word(s, "dd") || codec_ch(s, "dd", 1) || has_word(s, "ac3") || has_word(s, "ac-3") || strstr(s, "dolby digital")) au = "AC3";
  else if (has_word(s, "aac") || codec_ch(s, "aac", 0) || strstr(s, "aac2")) au = "AAC"; else if (has_word(s, "opus")) au = "Opus"; else if (has_word(s, "flac")) au = "FLAC"; else if (has_word(s, "mp3")) au = "MP3";
  int atmos = strstr(s, "atmos") != NULL; char a[24]; snprintf(a, sizeof a, "%s%s%s", au, *au && atmos ? " " : "", atmos ? "Atmos" : "");
  /* channels: the first "5 1" not glued to another number */
  char ch[8] = "";
  if (*a) for (const char *p = s; *p; p++) if (p[0] >= '1' && p[0] <= '9' && (p == s || (!is_dig((unsigned char)p[-1]) && p[-1] != '.')) && (p[1] == ' ' || p[1] == '.') && (p[2] == '0' || p[2] == '1') && !is_dig((unsigned char)p[3])) { snprintf(ch, sizeof ch, "%c.%c", p[0], p[2]); break; }
  snprintf(out, cap, "%s%s%s", a, ch[0] ? " " : "", ch);
}
/* the file size in MB from "29.26 GB", "700 MB", "1,4 GiB" */
static double size_mb(const char *t) {
  for (const char *p = t; *p; p++) {
    if (!is_dig((unsigned char)*p)) continue;
    const char *q = p; while (is_dig((unsigned char)*q)) q++;
    if ((*q == '.' || *q == ',') && is_dig((unsigned char)q[1])) { q++; while (is_dig((unsigned char)*q)) q++; }
    const char *e = q; while (*e == ' ') e++;
    char u[4] = { 0 }; for (int i = 0; i < 3 && e[i]; i++) u[i] = (char)(e[i] >= 'A' && e[i] <= 'Z' ? e[i] + 32 : e[i]);
    int ul = !strncmp(u, "gb", 2) ? 2 : !strncmp(u, "gib", 3) ? 3 : !strncmp(u, "mb", 2) ? 2 : !strncmp(u, "mib", 3) ? 3 : 0;
    if (!ul || wch((unsigned char)e[ul])) continue;
    char num[48]; size_t n = (size_t)(q - p) < sizeof num - 1 ? (size_t)(q - p) : sizeof num - 1; memcpy(num, p, n); num[n] = 0; char *c = strchr(num, ','); if (c) *c = '.';
    double v = atof(num); return v * (u[0] == 'g' ? 1000 : 1) * (ul == 3 ? (u[0] == 'g' ? 1.073741824 : 1.048576) : 1);
  }
  return 0;
}
static int ci_eq(const char *p, const char *w) { for (; *w; p++, w++) { char c = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p; if (c != *w) return 0; } return 1; }
static int num_at(const char *p) { long v = 0; while (is_dig((unsigned char)*p) && v < 100000000) v = v * 10 + (*p++ - '0'); return (int)v; }
/* the seeds a torrent stream announces ("👤 484", "Seeders: 12", "12 seeds"), -1 when it does not say */
static int seeds_of(const char *t) {
  for (const char *p = t; (p = strstr(p, "\xf0\x9f\x91\xa4")); p++) { const char *q = p + 4; while (*q == ' ') q++; if (is_dig((unsigned char)*q)) return num_at(q); }
  for (const char *p = t; *p; p++) {
    if (!ci_eq(p, "seed") || (p > t && wch((unsigned char)p[-1]))) continue;
    const char *q = p + 4; if (ci_eq(q, "er")) q += 2; if (*q == 's' || *q == 'S') q++; while (*q == ' ') q++; if (*q == ':' || *q == '=') q++; while (*q == ' ') q++;
    if (is_dig((unsigned char)*q)) return num_at(q);
  }
  for (const char *p = t; *p; p++) { if (!is_dig((unsigned char)*p)) continue; const char *q = p; while (is_dig((unsigned char)*q)) q++; while (*q == ' ') q++; if (ci_eq(q, "seed")) return num_at(p); }
  return -1;
}
static int res_n(const char *r) { return !strcmp(r, "8K") ? 4320 : !strcmp(r, "4K") ? 2160 : !strcmp(r, "1440p") ? 1440 : !strcmp(r, "1080p") ? 1080 : !strcmp(r, "720p") ? 720 : !strcmp(r, "SD") ? 480 : 0; }
static double by_res(int r, double r2160, double r1440, double r1080, double r720, double r480) { return r == 2160 ? r2160 : r == 1440 ? r1440 : r == 1080 ? r1080 : r == 720 ? r720 : r480; }
/* Number#toFixed(1): half-way cases round up on the exact decimal value, as the web shows sizes */
static void to_fixed1(double v, char *out, size_t cap) {
  char b[64]; snprintf(b, sizeof b, "%.20f", v); char *d = strchr(b, '.'); if (!d) { snprintf(out, cap, "%s.0", b); return; }
  int up = d[2] >= '5'; d[2] = 0;
  if (up) { char *p = d + 1; for (;;) { if (p == d) p--; if (p < b) { memmove(b + 1, b, strlen(b) + 1); b[0] = '1'; break; } if (*p == '9') { *p = '0'; p--; continue; } (*p)++; break; } }
  snprintf(out, cap, "%s", b);
}

/* another track named beside a DTS / TrueHD one ("DTS-HD MA 5.1 + AC3", "TrueHD Atmos / DD 5.1"): the file has a
   sound this TV plays */
static int other_audio(const char *l) {
  return find_w(l, "ddp", 1, 0) || strstr(l, "dd+") || strstr(l, "eac3") || strstr(l, "e ac3") || strstr(l, "dolby digital") || has_word(l, "dd") || codec_ch(l, "dd", 1)
    || has_word(l, "ac3") || has_word(l, "aac") || codec_ch(l, "aac", 0) || has_word(l, "mp3") || has_word(l, "opus") || has_word(l, "flac");
}

/* ---- the score ------------------------------------------------------------------------------------ */
/* One stream for this TV, as one sum: the picture it gives here (capped at the panel), its source, audio and
   bitrate, minus a little for whatever needs the TV's fallback (Dolby Vision on a panel without it plays its HDR
   / SDR base, HDR is tone-mapped, a DTS / TrueHD track leans on the file's other tracks), plus how surely it
   plays (a debrid file is there, a torrent has its seeds). Only what can't play at all is left out: cams, debrid
   files not cached yet, torrents without peers. */
/* the languages a stream's text names (its audio, as addons write it: words, short tags, flags), against the user's
   audio and subtitle languages from the settings: a stream in the user's language first; one naming only others (a
   Russian dub for a French viewer) last, played only when nothing else can be; none named, the original: as it was */
static char prefAudio[8], prefSubs[8];
void best_set_langs(const char *audio, const char *subs) { snprintf(prefAudio, sizeof prefAudio, "%s", audio ? audio : ""); snprintf(prefSubs, sizeof prefSubs, "%s", subs ? subs : ""); }
static const struct { const char *code, *w[9], *flag, *flag2; } LANG[] = {
  { "eng", { "english", "eng", NULL }, "\xf0\x9f\x87\xac\xf0\x9f\x87\xa7", "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8" },
  { "fre", { "french", "fre", "fra", "vf", "vff", "vfq", "vfi", "truefrench", "francais" }, "\xf0\x9f\x87\xab\xf0\x9f\x87\xb7", NULL },
  { "spa", { "spanish", "spa", "esp", "castellano", "latino", "espanol", NULL }, "\xf0\x9f\x87\xaa\xf0\x9f\x87\xb8", "\xf0\x9f\x87\xb2\xf0\x9f\x87\xbd" },
  { "ger", { "german", "ger", "deu", "deutsch", NULL }, "\xf0\x9f\x87\xa9\xf0\x9f\x87\xaa", NULL },
  { "ita", { "italian", "ita", "italiano", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb9", NULL },
  { "por", { "portuguese", "por", "dublado", "portugues", NULL }, "\xf0\x9f\x87\xb5\xf0\x9f\x87\xb9", "\xf0\x9f\x87\xa7\xf0\x9f\x87\xb7" },
  { "rus", { "russian", "rus", NULL }, "\xf0\x9f\x87\xb7\xf0\x9f\x87\xba", NULL },
  { "ukr", { "ukrainian", "ukr", NULL }, "\xf0\x9f\x87\xba\xf0\x9f\x87\xa6", NULL },
  { "pol", { "polish", "pol", "lektor", NULL }, "\xf0\x9f\x87\xb5\xf0\x9f\x87\xb1", NULL },
  { "tur", { "turkish", "tur", NULL }, "\xf0\x9f\x87\xb9\xf0\x9f\x87\xb7", NULL },
  { "ara", { "arabic", "ara", NULL }, "\xf0\x9f\x87\xb8\xf0\x9f\x87\xa6", NULL },
  { "dut", { "dutch", "nld", NULL }, "\xf0\x9f\x87\xb3\xf0\x9f\x87\xb1", NULL },
  { "hin", { "hindi", "hin", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb3", NULL },
  { "jpn", { "japanese", "jpn", NULL }, "\xf0\x9f\x87\xaf\xf0\x9f\x87\xb5", NULL },
  { "kor", { "korean", "kor", NULL }, "\xf0\x9f\x87\xb0\xf0\x9f\x87\xb7", NULL },
  { "chi", { "chinese", "chi", "mandarin", NULL }, "\xf0\x9f\x87\xa8\xf0\x9f\x87\xb3", NULL },
  { "swe", { "swedish", "swe", NULL }, "\xf0\x9f\x87\xb8\xf0\x9f\x87\xaa", NULL },
  { "heb", { "hebrew", "heb", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb1", NULL },
  /* (no short tag that is also a word in titles: dan, fin, nor, ind, per, vie, rum, gre, bul, ces, romana) */
  { "hun", { "hungarian", "hun", "magyar", NULL }, "\xf0\x9f\x87\xad\xf0\x9f\x87\xba", NULL },
  { "cze", { "czech", "cze", "cz", "cesky", NULL }, "\xf0\x9f\x87\xa8\xf0\x9f\x87\xbf", NULL },
  { "slo", { "slovak", "slk", "slovensky", NULL }, "\xf0\x9f\x87\xb8\xf0\x9f\x87\xb0", NULL },
  { "rum", { "romanian", "ron", NULL }, "\xf0\x9f\x87\xb7\xf0\x9f\x87\xb4", NULL },
  { "gre", { "greek", "ell", NULL }, "\xf0\x9f\x87\xac\xf0\x9f\x87\xb7", NULL },
  { "bul", { "bulgarian", NULL }, "\xf0\x9f\x87\xa7\xf0\x9f\x87\xac", NULL },
  { "srp", { "serbian", "srp", "srpski", NULL }, "\xf0\x9f\x87\xb7\xf0\x9f\x87\xb8", NULL },
  { "hrv", { "croatian", "hrv", "hrvatski", NULL }, "\xf0\x9f\x87\xad\xf0\x9f\x87\xb7", NULL },
  { "dan", { "danish", "dansk", NULL }, "\xf0\x9f\x87\xa9\xf0\x9f\x87\xb0", NULL },
  { "nor", { "norwegian", "norsk", NULL }, "\xf0\x9f\x87\xb3\xf0\x9f\x87\xb4", NULL },
  { "fin", { "finnish", "suomi", NULL }, "\xf0\x9f\x87\xab\xf0\x9f\x87\xae", NULL },
  { "ind", { "indonesian", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xa9", NULL },
  { "vie", { "vietnamese", NULL }, "\xf0\x9f\x87\xbb\xf0\x9f\x87\xb3", NULL },
  { "per", { "persian", "farsi", NULL }, "\xf0\x9f\x87\xae\xf0\x9f\x87\xb7", NULL } };
#define NLANG (int)(sizeof LANG / sizeof LANG[0])
typedef unsigned long long LangSet; /* one bit a language (32 of them now: past an int's bits soon) */
static LangSet langs_named(const char *raw, const char *l) { LangSet m = 0; for (int i = 0; i < NLANG; i++) { int f = 0;
    for (int k = 0; k < 9 && LANG[i].w[k] && !f; k++) if (has_word(l, LANG[i].w[k])) f = 1;
    if (!f && LANG[i].flag && strstr(raw, LANG[i].flag)) f = 1; if (!f && LANG[i].flag2 && strstr(raw, LANG[i].flag2)) f = 1;
    if (f) m |= 1ull << i; } return m; }
static int lang_index(const char *code) { for (int i = 0; i < NLANG; i++) if (code && !strcmp(LANG[i].code, code)) return i; return -1; }
static int lang_score(const char *raw, const char *l) { int ia = lang_index(prefAudio), is = lang_index(prefSubs), ie = lang_index("eng"); if (ia < 0) ia = ie; /* (no audio language set: English) */
  LangSet m = langs_named(raw, l); int multi = has_word(l, "multi") || has_word(l, "dual") || strstr(l, "multi audio") != NULL, sc = 0;
  if (ia >= 0 && m) { if (m & (1ull << ia)) sc += 60; else if (ie >= 0 && (m & (1ull << ie))) sc += 0; else if (multi) sc -= 20; else sc -= 160; } /* the user's audio named: first; else English (as one with none named, the original); only others named: last */
  if (is >= 0 && is != ia) { const char *sw[] = { "vost", "vostfr", "subbed", "subs", "sub", NULL }; int subWord = 0; for (int k = 0; sw[k]; k++) if (has_word(l, sw[k])) subWord = 1; if (subWord && (m & (1ull << is))) sc += 12; }
  return sc; }
#ifndef SB_BEST_PURE
static int panelVerified;
#endif
static int save_data(void) {
#ifdef SB_BEST_PURE
  const char *m = getenv("SB_MAX_QUALITY");
  return m && !strcmp(m, "save");
#else
  return !strcmp(store_get("maxQuality", "smart"), "save");
#endif
}
static int smart_quality(void) {
#ifdef SB_BEST_PURE
  const char *m = getenv("SB_MAX_QUALITY");
  return m && !strcmp(m, "smart");
#else
  return !strcmp(store_get("maxQuality", "smart"), "smart");
#endif
}
static const char *source_filter(void) {
#ifdef SB_BEST_PURE
  const char *f = getenv("SB_SOURCE_FILTER");
  return f ? f : "natural";
#else
  return store_get("sourceFilter", "natural");
#endif
}
static double direct_margin(void) { return smart_quality() || save_data() ? 1.35 : 1.15; }
static int rate(const Stream *s, const TvCaps *c, double mbps, double dur, BestRate *o, int *resOut) {
  char t[2048], l[2048]; best_stream_info(s, t, sizeof t); lower(t, l, sizeof l); blank(l, "._-[]()");
  int p2p = s->p2p;
  static const char *CAM[] = { "cam", "camrip", "hdcam", "ts", "hdts", "telesync", "tc", "telecine", "scr", "screener", "dvdscr" };
  for (size_t i = 0; i < sizeof CAM / sizeof CAM[0]; i++) if (has_word(l, CAM[i])) return 0;
  if (!p2p) { char nt[1100], raw[1100]; snprintf(raw, sizeof raw, "%s %s", s->name, s->title); lower(raw, nt, sizeof nt); /* debrid, not in the cloud yet */
    if (strstr(nt, "download]") || strstr(nt, "uncached") || strstr(nt, "needs to download") || strstr(nt, "\xe2\x8f\xb3")) return 0; }
  int sd = p2p ? seeds_of(t) : -1; if (p2p && sd >= 0 && sd < 8) return 0; /* a torrent needs a healthy swarm: a thin one stalls */
  const char *rl = best_res_of(t); int r = res_n(rl), rr = r ? r : 720; char hd[32], au[32], a0[32]; best_hdr_of(t, hd, sizeof hd); best_audio_of(t, au, sizeof au);
  snprintf(a0, sizeof a0, "%s", au); { char *sp = strchr(a0, ' '); if (sp) *sp = 0; }
  if (r > (c->maxRes ? c->maxRes : 1080)) return 0; /* above the panel's resolution: the TV fails to play it */
  int maxQ = best_max_quality(), cleanS = best_clean_source();
  double sc = by_res(rr, maxQ ? 480 : 400, maxQ ? 380 : 340, 300, 200, 80);
  if (!r) sc -= 40;
  int isRemux = strstr(l, "remux") != NULL;
  int isBluray = !isRemux && (has_word(l, "bluray") || strstr(l, "blu ray") != NULL);
  int isRip = strstr(l, "bdrip") || strstr(l, "brrip") || strstr(l, "hdrip") || has_word(l, "dvdrip");
  int isWebDl = has_word(l, "webdl") || strstr(l, "web dl") != NULL;
  int isWebRip = strstr(l, "webrip") != NULL;
  sc += isRemux ? (cleanS ? 45 : 30) : isBluray ? (cleanS ? 32 : 24) : isWebDl ? (cleanS ? 22 : 20) : isRip ? (cleanS ? 4 : 24) : isWebRip ? (cleanS ? 6 : 20) : has_word(l, "web") ? 18 : strstr(l, "hdtv") ? (cleanS ? -12 : 4) : 0;
  if (cleanS) {
    if (has_word(l, "yify") || has_word(l, "yts")) sc -= 40;
    if (strstr(l, "hdrip") || strstr(l, "dvdrip")) sc -= 25;
    if (has_word(l, "upscale") || has_word(l, "upscaled")) sc -= 25;
  }
  if (hd[0]) sc += c->hdr ? (maxQ ? 18 : 12) : -10;
  int dv = has_word(l, "dv") || has_word(l, "dv5") || has_word(l, "dovi") || has_word(l, "dolby vision"); if (dv) sc += c->dv ? (maxQ ? 26 : 20) : (strstr(l, "hdr") ? -5 : -30); /* the TV's own Dolby Vision first; without it the HDR base plays */
  int dm = best_dts_mode(), dts = dm != 2 && strstr(au, "DTS") != NULL, thd = strstr(au, "TrueHD") != NULL, cdts = dm == 1 ? 0 : c->dts; /* DTS: Off, neither favoured nor avoided; Convert, it will be; Auto, what was found out */
  /* In maxQuality mode, DTS/TrueHD convert on-device without touching 4K video, so don't let mute demote a Remux below compressed tracks */
  int mute = maxQ ? 0 : (((dts && !cdts && dm != 1) || (thd && !c->truehd)) && !other_audio(l)); /* nothing else named: the sound is the one this TV can't decode (DTS set to Convert: it will be) */
  if ((dts && cdts) || (thd && c->truehd)) sc += 16; /* the TV decodes the special track: the best sound it can give */
  else if (dts || thd) sc -= maxQ ? 4 : 45;            /* the file's other tracks have to stand in */
  else if (!strcmp(a0, "EAC3")) sc += 14; else if (!strcmp(a0, "AC3")) sc += 12; else if (!strcmp(a0, "AAC")) sc += 8; else if (!strcmp(a0, "Opus") || !strcmp(a0, "FLAC")) sc -= 15;
  if (strstr(au, "Atmos")) sc += 6;
  int nodec = dv && !c->dv && !strstr(l, "hdr") &&
      (has_word(l, "dv5") || strstr(l, "profile 5") || has_word(l, "p5")); if (has_word(l, "av1") && !c->av1) { sc -= 200; nodec = 1; } /* nothing to fall back to: the picture won't decode */
  { int ten = has_word(l, "10bit") || strstr(l, "10 bit") || has_word(l, "hi10") || has_word(l, "hi10p"), hevc = has_word(l, "x265") || has_word(l, "hevc") || has_word(l, "h265") || strstr(l, "h 265");
    int avc = has_word(l, "x264") || has_word(l, "h264") || strstr(l, "h 264") || has_word(l, "avc");
    if ((has_word(l, "hi10") || has_word(l, "hi10p") || (ten && avc)) && !hevc) return 0; /* 10-bit H.264 (Hi10P, common in anime): no TV's decoder takes it, the player only fails */
    if (hevc && ten && best_fmt_avoided(FMT_HEVC10)) return 0; /* (HEVC 10-bit this TV refused twice) */
    if (cleanS && hevc && ten) sc += 14;
    const char *filter = source_filter();
    if (!strcmp(filter, "film")) {
      if (has_word(l, "restored") || has_word(l, "restoration") || has_word(l, "remastered") || has_word(l, "remaster")) sc += 70;
      if (isBluray || isRemux) sc += 15;
    } else if (!strcmp(filter, "detail")) {
      if (isWebDl || isBluray || isRemux) sc += 20;
      if (ten && (hevc || has_word(l, "av1"))) sc += 32;
      if (has_word(l, "upscaled") || has_word(l, "upscale")) sc -= 60;
    } else if (!strcmp(filter, "sdr")) {
      if (dv || hd[0] || has_word(l, "hlg")) sc -= 130;
      else if (has_word(l, "sdr")) sc += 25;
    }
  }
  sc += lang_score(t, l); /* the user's languages (settings) */
  double mb = s->size > 0 ? s->size / 1e6 : size_mb(t), need = mb ? mb * 8 / (dur * 60) : by_res(rr, 22, 12, 8, 4, 2);
  if (mb) {
    sc += fmin(maxQ ? 36 : 18, need / by_res(rr, maxQ ? 35 : 20, 10, 6, 3, 1.5) * (maxQ ? 16 : 8)); /* more bitrate for the same picture: better */
    if (cleanS && need < by_res(rr, 12.0, 6.0, 3.5, 1.8, 0.9)) sc -= 25; /* low-bitrate re-encodes carry visible noise/blocking */
  }
  double line = mbps > 0 ? mbps : (smart_quality() || save_data() ? 25 : p2p ? 40 : 100), cap = p2p ? fmin(line, sd > 0 ? 2 + sd * 0.8 : 4) : line; /* a swarm gives roughly 0.8 Mbps a seed (1.5 promised too much: an anime swarm far away, a few seeds, crawled) */
  sc += p2p ? (sd < 0 ? -80 : fmin(45, 7 * log(sd + 1) / M_LN2) - 35) : 40; /* seeds unknown: its health can't be told */
  if (!o) return 1;
  o->s = s; o->sc = sc; o->need = need; o->knownSize = mb > 0; o->cap = cap; o->mute = mute; o->nodec = nodec; if (resOut) *resOut = r;
  /* the summary: "4K  ·  DV HDR10  ·  EAC3 Atmos 5.1  ·  29.3 GB  ·  484 seeds" */
  char parts[5][48]; int np = 0;
  if (*rl) snprintf(parts[np++], 48, "%s", rl);
  if (hd[0]) { char h2[32]; size_t k = 0; for (const char *p = hd; *p && k + 1 < sizeof h2; ) { if (!strncmp(p, " \xc2\xb7 ", 4)) { h2[k++] = ' '; p += 4; } else h2[k++] = *p++; } h2[k] = 0; snprintf(parts[np++], 48, "%s", h2); }
  if (au[0]) snprintf(parts[np++], 48, "%s", au);
  if (mb) { if (mb >= 1000) { char f[32]; to_fixed1(mb / 1000, f, sizeof f); snprintf(parts[np++], 48, "%s GB", f); } else snprintf(parts[np++], 48, "%.0f MB", floor(mb + 0.5)); }
  if (p2p) { if (sd >= 0) { char n[16]; snprintf(n, sizeof n, "%d", sd); snprintf(parts[np++], 48, "%s", T1("{n} seeds", "n", n)); } } else snprintf(parts[np++], 48, "%s", T("Direct"));
  size_t k = 0; o->sum[0] = 0; for (int i = 0; i < np; i++) k += snprintf(o->sum + k, k < sizeof o->sum ? sizeof o->sum - k : 0, "%s%s", i ? "  \xc2\xb7  " : "", parts[i]);
  return 1;
}
static const TvCaps FALLBACK = { 1080, 0, 0, 0, 0, 0 };
static const TvCaps FALLBACK_4K = { 2160, 0, 0, 0, 0, 0 };
/* c NULL: the kept caps, else a 1080p/2160p panel (a caller asking only for the summary line); mbps < 0: the measured speed */
int best_rate(const Stream *s, const TvCaps *c, double mbps, double durMin, BestRate *out) {
  if (!c) c = best_caps(); if (!c) c = best_max_quality() ? &FALLBACK_4K : &FALLBACK; if (mbps < 0) mbps = best_net_mbps();
  return rate(s, c, mbps, durMin > 0 ? durMin : 100, out, NULL); }
/* what a list shows of a stream (the player's sources): its facts, size and source, the release's name, and the one
   thing that matters most for this TV, if any (out: it won't play here at all). Read as the score reads it */
static const char *const LANG2[] = { "EN", "FR", "ES", "DE", "IT", "PT", "RU", "UK", "PL", "TR", "AR", "NL", "HI", "JA", "KO", "ZH", "SV", "HE", "HU", "CS", "SK", "RO", "EL", "BG", "SR", "HR", "DA", "NO", "FI", "ID", "VI", "FA" };
static void rel_name(const Stream *s, char *out, size_t cap) { /* the release: the file's name, else the title's line most like one (dots, digits, no spaces) */
  if (s->filename[0]) { snprintf(out, cap, "%s", s->filename); return; }
  const char *best = NULL; int bl = 0, bs = -1; const char *p = s->title;
  while (*p) { const char *e = strchr(p, '\n'); int l = e ? (int)(e - p) : (int)strlen(p), sc = 0, sp = 0; for (int i = 0; i < l; i++) { if (p[i] == '.') sc += 2; else if (is_dig((unsigned char)p[i])) sc++; else if (p[i] == ' ') sp++; }
    sc -= sp * 2; if (l > 8 && sc > bs) { bs = sc; best = p; bl = l; } if (!e) break; p = e + 1; }
  if (best && bs >= 4) { snprintf(out, cap, "%.*s", bl, best); return; }
  out[0] = 0; }
/* A prediction, independent of the quality preference and automatic pick.
   Direct files need room for bitrate peaks. Swarm speeds are less stable. */
#define PROV_MAX 24
#define PROV_TTL_MS (7.0 * 86400000.0)
typedef struct { char key[48]; int ok, fails, stalls; double updated; } ProvStat;
static ProvStat provStats[PROV_MAX];
static int provLoaded;

static void prov_key(const char *in, char *out, size_t cap) {
  out[0] = 0; if (!in || !*in) return;
  const char *p = in, *sch = strstr(in, "://");
  if (sch) {
    p = sch + 3;
    const char *at = strchr(p, '@'), *sl = strchr(p, '/');
    if (at && (!sl || at < sl)) p = at + 1; /* never leak userinfo */
  }
  size_t k = 0;
  for (; *p && *p != '/' && *p != '?' && *p != '#' && *p != ':' && k + 1 < cap; p++) {
    unsigned char c = (unsigned char)*p;
    if (isalnum(c) || c == '.' || c == '-' || c == '_') out[k++] = (char)tolower(c);
  }
  out[k] = 0;
}

#ifndef SB_BEST_PURE
static unsigned revision;
static void prov_load_once(void) {
  if (provLoaded) return; provLoaded = 1;
  const char *raw = store_get("provStats", "");
  if (!raw || !*raw) return;
  cJSON *arr = cJSON_Parse(raw);
  if (!cJSON_IsArray(arr)) { cJSON_Delete(arr); return; }
  int i = 0; const cJSON *it; double now = (double)time(NULL) * 1000.0;
  cJSON_ArrayForEach(it, arr) {
    if (i >= PROV_MAX) break;
    const char *k = js_str(it, "k", ""); double upd = js_num(it, "t", 0);
    if (!*k || now - upd > PROV_TTL_MS) continue;
    snprintf(provStats[i].key, sizeof provStats[i].key, "%s", k);
    provStats[i].ok = (int)js_num(it, "o", 0);
    provStats[i].fails = (int)js_num(it, "f", 0);
    provStats[i].stalls = (int)js_num(it, "s", 0);
    provStats[i].updated = upd;
    i++;
  }
  cJSON_Delete(arr);
}
static void prov_save(void) {
  cJSON *arr = cJSON_CreateArray();
  for (int i = 0; i < PROV_MAX; i++) {
    if (!provStats[i].key[0]) continue;
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "k", provStats[i].key);
    cJSON_AddNumberToObject(o, "o", provStats[i].ok);
    cJSON_AddNumberToObject(o, "f", provStats[i].fails);
    cJSON_AddNumberToObject(o, "s", provStats[i].stalls);
    cJSON_AddNumberToObject(o, "t", provStats[i].updated);
    cJSON_AddItemToArray(arr, o);
  }
  char *s = cJSON_PrintUnformatted(arr); cJSON_Delete(arr);
  if (s) { store_set("provStats", s); free(s); }
}
#else
static void prov_load_once(void) { provLoaded = 1; }
static void prov_save(void) { }
#endif

void best_record_outcome(const char *addonOrUrl, int ok, int netStalls, int userPauseOrGlobalOffline) {
  if (userPauseOrGlobalOffline) return; /* never punish provider on user pause or local/global offline loss */
  char k[48]; prov_key(addonOrUrl, k, sizeof k); if (!k[0]) return;
  prov_load_once();
  double now = (double)time(NULL) * 1000.0;
  int slot = -1, oldest = 0;
  for (int i = 0; i < PROV_MAX; i++) {
    if (!strcmp(provStats[i].key, k)) { slot = i; break; }
    if (!provStats[i].key[0] && slot < 0) slot = i;
    if (provStats[i].updated < provStats[oldest].updated) oldest = i;
  }
  if (slot < 0) { slot = oldest; memset(&provStats[slot], 0, sizeof provStats[slot]); }
  if (!provStats[slot].key[0] || strcmp(provStats[slot].key, k)) snprintf(provStats[slot].key, sizeof provStats[slot].key, "%s", k);
  if (ok) provStats[slot].ok++; else provStats[slot].fails++;
  if (netStalls > 0) provStats[slot].stalls += netStalls;
  provStats[slot].updated = now;
  prov_save();
#ifndef SB_BEST_PURE
  revision++;
#endif
}

int best_provider_unstable(const char *addonOrUrl, char *reasonOut, size_t cap) {
  char k[48]; prov_key(addonOrUrl, k, sizeof k); if (!k[0]) return 0;
  prov_load_once();
  double now = (double)time(NULL) * 1000.0;
  for (int i = 0; i < PROV_MAX; i++) {
    if (strcmp(provStats[i].key, k)) continue;
    if (now - provStats[i].updated > PROV_TTL_MS) return 0;
    int tot = provStats[i].ok + provStats[i].fails;
    if (tot >= 2 && (provStats[i].fails * 2 >= tot || provStats[i].stalls >= tot * 2)) {
      if (reasonOut && cap) snprintf(reasonOut, cap, "%s", T("Provider unstable recently"));
      return 1;
    }
  }
  return 0;
}

static StreamRating stream_rating(double avg, double link, int p2p, int seeds,
                                  int uncached, int incompatible, int uncertain) {
  if (incompatible) return STREAM_UNSUPPORTED;
  if (p2p && seeds == 0) return STREAM_STUTTER;
  if (!(avg > 0 && link > 0)) return STREAM_UNKNOWN;
  if (avg > link) return STREAM_STUTTER;
  if (uncached || (p2p && seeds >= 0 && seeds < 8)) return STREAM_MAY_STUTTER;
  /* Seed counts and an Internet speed test cannot measure a swarm. */
  if (p2p || uncertain) return STREAM_UNKNOWN;
  return avg * 1.35 <= link ? STREAM_GOOD : STREAM_MAY_STUTTER;
}
void best_facts(const Stream *s, const TvCaps *c, double mbps, double durMin, BestFacts *f) {
  memset(f, 0, sizeof *f);
  if (!c) c = best_caps();
  int knownTV = c && c->maxRes > 0;
#ifndef SB_BEST_PURE
  knownTV = knownTV && panelVerified;
#endif
  if (!c) c = best_max_quality() ? &FALLBACK_4K : &FALLBACK;
  if (mbps < 0) mbps = best_net_mbps();
  char t[2048], l[2048]; best_stream_info(s, t, sizeof t); lower(t, l, sizeof l); blank(l, "._-[]()");
  const char *rl = best_res_of(t); int r = res_n(rl); char hd[32], au[32]; best_hdr_of(t, hd, sizeof hd); best_audio_of(t, au, sizeof au);
  { char h2[32]; size_t k = 0; for (const char *p = hd; *p && k + 1 < sizeof h2; ) { if (!strncmp(p, " \xc2\xb7 ", 4)) { h2[k++] = ' '; p += 4; } else h2[k++] = *p++; } h2[k] = 0; snprintf(hd, sizeof hd, "%s", h2); }
  /* the languages it names (as the score reads them), three at most; "Multi" when it says so and names none */
  char lg[32] = ""; { LangSet m = langs_named(t, l); int n = 0; size_t o = 0; for (int i = 0; i < NLANG && n < 3; i++) if (m & (1ull << i)) { o += snprintf(lg + o, sizeof lg - o, "%s%s", n ? " " : "", LANG2[i]); n++; }
    if (!n && (has_word(l, "multi") || has_word(l, "dual"))) snprintf(lg, sizeof lg, "Multi"); }
  const char *parts[4]; int np = 0; if (*rl) parts[np++] = rl; if (hd[0]) parts[np++] = hd; if (au[0]) parts[np++] = au; if (lg[0]) parts[np++] = lg;
  { size_t k = 0; for (int i = 0; i < np; i++) k += snprintf(f->facts + k, k < sizeof f->facts ? sizeof f->facts - k : 0, "%s%s", i ? "  \xc2\xb7  " : "", parts[i]); }
  double mb = s->size > 0 ? s->size / 1e6 : size_mb(t); int p2p = s->p2p, sd = p2p ? seeds_of(t) : -1;
  { char sz[24] = "", so[48]; if (mb >= 1000) { char g[16]; to_fixed1(mb / 1000, g, sizeof g); snprintf(sz, sizeof sz, "\xe2\x80\x8e%s GB", g); } else if (mb > 0) snprintf(sz, sizeof sz, "\xe2\x80\x8e%.0f MB", floor(mb + 0.5)); /* (a left-to-right mark first: in a right-to-left line the figure and its unit stay "61.7 GB") */
    if (p2p) { if (sd >= 0) { char n[16]; snprintf(n, sizeof n, "%d", sd); snprintf(so, sizeof so, "%s", T1("{n} seeds", "n", n)); } else snprintf(so, sizeof so, "%s", T("Torrents")); } else snprintf(so, sizeof so, "%s", T("Direct"));
    snprintf(f->meta, sizeof f->meta, "%s%s%s", sz, sz[0] ? "  \xc2\xb7  " : "", so); }
  rel_name(s, f->rel, sizeof f->rel);
  /* what matters most here, first: what won't play at all, then what is slow or loses something */
  static const char *CAM[] = { "cam", "camrip", "hdcam", "hdts", "telesync", "telecine", "screener", "dvdscr" };
  int cam = 0; for (size_t i = 0; i < sizeof CAM / sizeof CAM[0]; i++) if (has_word(l, CAM[i])) cam = 1;
  int ten = has_word(l, "10bit") || strstr(l, "10 bit") || has_word(l, "hi10") || has_word(l, "hi10p"), hevc = has_word(l, "x265") || has_word(l, "hevc") || has_word(l, "h265") || strstr(l, "h 265");
  int avc = has_word(l, "x264") || has_word(l, "h264") || strstr(l, "h 264") || has_word(l, "avc"), hi10 = (has_word(l, "hi10") || has_word(l, "hi10p") || (ten && avc)) && !hevc;
  int maxr = c->maxRes ? c->maxRes : 1080;
  int unc = 0; if (!p2p) { char nt[1100], raw[1100]; snprintf(raw, sizeof raw, "%s %s", s->name, s->title); lower(raw, nt, sizeof nt); unc = strstr(nt, "download]") || strstr(nt, "uncached") || strstr(nt, "needs to download") || strstr(nt, "\xe2\x8f\xb3"); }
  int dm = best_dts_mode(), dts = dm != 2 && strstr(au, "DTS") != NULL, thd = strstr(au, "TrueHD") != NULL, cdts = dm == 1 ? 1 : c->dts, mute = ((dts && !cdts) || (thd && !c->truehd)) && !other_audio(l);
  double avg = mb > 0 && durMin > 0 ? mb * 8 / (durMin * 60) : 0;
  double need = avg * (p2p ? 1.6 : 1.35);
  double line = mbps > 0 ? mbps : 0;
  int dv5 = !c->dv && !strstr(l, "hdr") && (has_word(l, "dv5") ||
      ((has_word(l, "dv") || has_word(l, "dovi") || has_word(l, "dolby vision")) &&
       (has_word(l, "p5") || strstr(l, "profile 5"))));
  int incompatible = hi10 || r > maxr || (has_word(l, "av1") && !c->av1) ||
                     (hevc && ten && best_fmt_avoided(FMT_HEVC10)) || dv5;
  if (s->url[0] || p2p) {
    int uncertain = !knownTV || !r || cam || mute ||
                    !(hevc || avc || has_word(l, "av1") || has_word(l, "vp9"));
    /* Never classify missing TV device info (!knownTV) as confirmed Unsupported */
    f->rating = stream_rating(avg, line, p2p, sd, unc, knownTV && incompatible, uncertain);
    char provReason[128] = "";
    const char *provId = s->addon[0] ? s->addon : s->url;
    if (f->rating == STREAM_GOOD && best_provider_unstable(provId, provReason, sizeof provReason)) {
      f->rating = STREAM_MAY_STUTTER;
      if (!f->warn[0] && provReason[0]) snprintf(f->warn, sizeof f->warn, "%s", provReason);
    }
  }
  char rb[16]; snprintf(rb, sizeof rb, "%dp", maxr >= 2160 ? 2160 : maxr);
  if (cam) { f->out = 1; snprintf(f->warn, sizeof f->warn, "%s", T("Camera recording")); }
  else if (hi10 || (knownTV && dv5)) { f->out = 1; snprintf(f->warn, sizeof f->warn, "%s", T("The video format isn\xe2\x80\x99t supported by this TV")); }
  else if (knownTV && r > maxr) { f->out = 1; snprintf(f->warn, sizeof f->warn, "%s", T1("Above your TV\xe2\x80\x99s {r}", "r", rb)); }
  else if (knownTV && has_word(l, "av1") && !c->av1) { f->out = 1; snprintf(f->warn, sizeof f->warn, "%s", T("This TV can\xe2\x80\x99t play AV1 video")); }
  else if (hevc && ten && best_fmt_avoided(FMT_HEVC10)) { f->out = 1; snprintf(f->warn, sizeof f->warn, "%s", T("This TV can\xe2\x80\x99t play HEVC 10-bit video")); }
  else if (unc) snprintf(f->warn, sizeof f->warn, "%s", T("Not cached yet: slow to start"));
  else if (p2p && sd >= 0 && sd < 8) snprintf(f->warn, sizeof f->warn, "%s", T("Few seeds: slow to start")); /* (how many is in its meta; a number here would need each language's plural forms) */
  else if (knownTV && mute) snprintf(f->warn, sizeof f->warn, "%s", dts ? T("DTS sound: this TV can\xe2\x80\x99t play it") : T("This TV can\xe2\x80\x99t play this video\xe2\x80\x99s sound (DTS or TrueHD)"));
  else if (need > 0 && line > 0 && need > line) snprintf(f->warn, sizeof f->warn, "%s", T("Too heavy for your internet speed"));
}
/* The TV's own resolution first (never above it), lower pictures only after it, and only among streams the line
   carries without buffering: a file's average bitrate (its size over the running time) plus headroom must fit the
   speed measured when the setting was switched on: 15% for a direct (debrid) file, a steady line the player buffers
   ahead on (30% kept an 80 GB remux off a 100 Mbit/s TV that measures 90), 60% for a torrent, whose swarm is uneven. The first resolution with such a stream wins (its
   best one); when nothing fits anywhere, the lightest stream at the TV's resolution. */
const Stream *best_pick(const Stream *const *list, int n, double durMin, const TvCaps *c, double mbps, BestRate *out) {
  int maxQ = best_max_quality(), saving = save_data(), smart = saving || smart_quality();
  double margin = direct_margin();
  if (!c) { c = best_caps(); if (!c) c = maxQ ? &FALLBACK_4K : &FALLBACK; }
  if (mbps < 0) mbps = best_net_mbps();
  if (durMin <= 0) durMin = 100;
  int mx = c->maxRes ? c->maxRes : (maxQ ? 2160 : 1080);
  BestRate *rs = n > 0 ? malloc(n * sizeof *rs) : NULL; int *tk = n > 0 ? malloc(n * sizeof *tk) : NULL, m = 0;
  if (n > 0 && (!rs || !tk)) { free(rs); free(tk); return NULL; }
  for (int i = 0; i < n; i++) { int res = 0; if (!list[i] || !list[i]->url[0] || !rate(list[i], c, mbps, durMin, &rs[m], &res)) continue; tk[m++] = res == mx ? 0 : 1 + (mx - res); }
  { /* what can play here first: a picture this TV won't decode (nodec: AV1 without its decoder) is left out while anything
       else can play (the resolution tiers below took such a file at the TV's own resolution over a playable one a tier
       down: a stream that never starts). Sound it can't decode (mute: DTS / TrueHD) stays a soft preference only: it is
       converted here and plays (the user's rule: no hard rules where there is a fallback) */
    int ok = 0; for (int i = 0; i < m; i++) if (!rs[i].nodec) ok = 1;
    if (ok) { int w = 0; for (int i = 0; i < m; i++) if (!rs[i].nodec) { rs[w] = rs[i]; tk[w] = tk[i]; w++; } m = w; }
    /* then a direct (debrid) file: always taken over a torrent, whatever their scores (it starts at once, never waits on a swarm) */
    int direct = 0; for (int i = 0; i < m; i++) if (!rs[i].s->p2p) direct = 1;
    if (direct) { int w = 0; for (int i = 0; i < m; i++) if (!rs[i].s->p2p) { rs[w] = rs[i]; tk[w] = tk[i]; w++; } m = w; } }
  /* A guessed bitrate must not displace a known sustainable file. */
  if (smart && mbps > 0) {
    int fit = 0;
    for (int i = 0; i < m; i++)
      if (rs[i].knownSize && rs[i].need * (rs[i].s->p2p ? 1.6 : margin) <= rs[i].cap) fit = 1;
    if (fit) {
      int w = 0;
      for (int i = 0; i < m; i++) if (rs[i].knownSize) { rs[w] = rs[i]; tk[w++] = tk[i]; }
      m = w;
    }
  }
  const BestRate *best = NULL;
  /* Smart reserves 35% for peaks and compares lower tiers if necessary.
     Explicit Maximum keeps the highest direct resolution even on a slower link. */
  for (int done = 0, cur = -1; !best && !done; ) {
    int next = -1; for (int i = 0; i < m; i++) if (tk[i] > cur && (next < 0 || tk[i] < next)) next = tk[i];
    if (next < 0) { done = 1; break; } cur = next;
    for (int i = 0; i < m; i++) {
      if (tk[i] != cur) continue;
      if (saving && !rs[i].s->p2p && (mbps <= 0 || rs[i].need * margin <= rs[i].cap)) {
        /* Different encodes of the same resolution. Prefer measured sizes and
           avoid trading a sharp copy for a severely compressed one. */
        int height = cur ? mx + 1 - cur : mx;
        double floorRate = by_res(height, 12, 8, 4, 2, 1);
        if (best && best->knownSize != rs[i].knownSize) {
          if (rs[i].knownSize) best = &rs[i];
          continue;
        }
        int decent = rs[i].need >= floorRate, prev = best && best->need >= floorRate;
        if (!best || decent > prev || (decent == prev &&
            (rs[i].need == best->need ? rs[i].sc > best->sc :
             decent ? rs[i].need < best->need : rs[i].need > best->need))) best = &rs[i];
      } else if (maxQ && !smart && !rs[i].s->p2p) {
        /* Within the same resolution prefer an encode the measured link can sustain. */
        int fits = mbps <= 0 || rs[i].need * margin <= rs[i].cap;
        int currentFits = best && (mbps <= 0 || best->need * margin <= best->cap);
        int lighter = best && !fits && !currentFits && rs[i].need != best->need;
        if (!best || fits > currentFits || (fits == currentFits &&
            (lighter ? rs[i].need < best->need : rs[i].sc > best->sc)))
          best = &rs[i];
      } else if (rs[i].need * (rs[i].s->p2p ? 1.6 : margin) <= rs[i].cap && (!best || rs[i].mute < best->mute || (rs[i].mute == best->mute && rs[i].sc > best->sc))) {
        best = &rs[i];
      }
    }
    if (!best && maxQ && !smart) {
      for (int i = 0; i < m; i++) if (tk[i] == cur && (!best || rs[i].sc > best->sc)) best = &rs[i];
    }
  }
  /* When every copy exceeds the link, minimize rebuffering across resolutions. */
  if (!best && smart) {
    for (int i = 0; i < m; i++)
      if (!best || rs[i].need < best->need || (rs[i].need == best->need && rs[i].sc > best->sc))
        best = &rs[i];
  }
  if (!best && m) { int top = tk[0]; for (int i = 1; i < m; i++) if (tk[i] < top) top = tk[i];
    for (int i = 0; i < m; i++) if (tk[i] == top && (!best || rs[i].mute < best->mute || (rs[i].mute == best->mute && (rs[i].need < best->need || (rs[i].need == best->need && rs[i].sc > best->sc))))) best = &rs[i]; }
  const Stream *s = best ? best->s : NULL; if (best && out) *out = *best;
  free(rs); free(tk); return s;
}

#ifdef SB_BEST_PURE
int best_dts_mode(void) { return 0; } /* the scoring test: Auto, as the web app scores */
int best_max_quality(void) { const char *e = getenv("SB_MAX_QUALITY"); return e && (!strcmp(e, "1") || !strcmp(e, "smart") || !strcmp(e, "save")); }
int best_clean_source(void) { const char *e = getenv("SB_CLEAN_SOURCE"); return e && !strcmp(e, "1"); }
#endif
#ifndef SB_BEST_PURE
int best_on(void) { return !strcmp(store_get("autoBest", "false"), "true"); }
int best_max_quality(void) { return strcmp(store_get("maxQuality", "smart"), "balanced") != 0; }
int best_clean_source(void) { return 1; }
int best_runtime(const cJSON *meta) {
  const cJSON *rt = meta ? cJSON_GetObjectItemCaseSensitive(meta, "runtime") : NULL; char b[64] = "";
  if (cJSON_IsString(rt) && rt->valuestring) snprintf(b, sizeof b, "%s", rt->valuestring); else if (cJSON_IsNumber(rt)) snprintf(b, sizeof b, "%g", rt->valuedouble);
  int d = sb_runtime_min(b);
  if (!d) {
    char *end = NULL; double minutes = strtod(b, &end);
    if (end != b && !*end && minutes >= 1 && minutes <= 1440) d = (int)round(minutes);
  }
  return d > 0 && d <= 1440 ? d : 0;
}
int best_dur(const cJSON *meta, const char *type) {
  int d = best_runtime(meta); if (d) return d;
  { const char *id = js_str(meta, "id", ""); int anime = !strncmp(id, "kitsu:", 6) || !strncmp(id, "mal:", 4) || !strncmp(id, "anilist:", 8); const cJSON *g; cJSON_ArrayForEach(g, js_arr(meta, "genres")) if (cJSON_IsString(g) && (!strcasecmp(g->valuestring, "anime") || !strcasecmp(g->valuestring, "animation"))) anime = anime || (type && !strcmp(type, "series"));
    if (anime) return type && !strcmp(type, "series") ? 24 : 100; } /* (an anime episode: 24 min, not 45: its bitrate was taken for half what it is) */
  return type && !strcmp(type, "series") ? 45 : 110;
}

/* ---- worker results, handed to the main thread ------------------------------------------------------ */
static unsigned revision;
unsigned best_revision(void) { return revision; }
static pthread_mutex_t mailMu = PTHREAD_MUTEX_INITIALIZER;
static struct { int capsReady, capsSure, dtsCfg, speedReady, speedOk, probeReady; double probe; TvCaps caps; double mbps; } mail;

/* ---- what the TV can show and decode ---------------------------------------------------------------- */
static TvCaps caps; static int capsKnown = -1, capsAsking;
typedef struct { void (*cb)(const TvCaps *, void *); void *ud; } CapsWait;
static CapsWait capsWaits[8]; static int nCapsWaits;
const TvCaps *best_caps(void) {
  if (capsKnown < 0) { const cJSON *n = store_node("tvCaps2"); capsKnown = 0;
    if (cJSON_IsObject(n) && cJSON_GetObjectItemCaseSensitive(n, "maxRes")) { panelVerified = 1; caps.maxRes = (int)js_num(n, "maxRes", 1080); caps.hdr = js_bool(n, "hdr", 0); caps.dv = js_bool(n, "dv", 0); caps.av1 = js_bool(n, "av1", 0); caps.truehd = js_bool(n, "truehd", 0); capsKnown = 1;
      caps.dts = best_learned("dts") == 1 || (best_learned("dts") < 0 && js_bool(n, "dtsCfg", 0));
      /* what playback taught: a format this TV refused twice counts as one it can't play (never lock 4K down in maxQuality mode) */
      if (best_fmt_avoided(FMT_AV1)) caps.av1 = 0; if (best_fmt_avoided(FMT_DV)) caps.dv = 0; if (best_fmt_avoided(FMT_HDR)) caps.hdr = 0;
      if ((!best_max_quality() || smart_quality() || save_data()) && best_fmt_avoided(FMT_4K) && caps.maxRes > 1080) caps.maxRes = 1080; } } /* the old "dts" (a guess from the webOS release) no longer counts */ /* the old "dts" (a guess from the webOS release) no longer counts */
  if (capsKnown > 0 && caps.dts && best_tv_lacks_dts()) caps.dts = 0; /* (#43: the year known after the caps were read) */
  return capsKnown > 0 ? &caps : NULL;
}
/* the learned flags sit beside the asked ones in tvCaps2 ("dtsLearned", "hlsHevcOk", "dv81Hls", "dv5Hls"): kept when the caps are asked again */
static const char *learned_key(const char *what) { return !strcmp(what, "dts") ? "dtsLearned" : what; }
/* Settings > Audio > DTS sound: "auto" (playback finds out), "convert" (always converted), "off" (the TV plays it) */
int best_dts_mode(void) { const char *m = store_get("dtsMode", "auto"); return !strcmp(m, "convert") ? 1 : !strcmp(m, "off") ? 2 : 0; }
/* once, from this version: what the local stream taught before is forgotten (a failed restart there could end the next
   attempt too), so each TV tries the converted stream again; what the TV taught about DTS stays */
static void learned_reset_once(void) {
  static int done; if (done) return; done = 1;
  if (!strcmp(store_get("learnedReset", ""), "3")) return; /* (3: 1.1.2 forgets again, as a slow torrent could have taught "no" before) */
  const cJSON *o = store_node("tvCaps2");
  if (cJSON_IsObject(o) && (cJSON_GetObjectItemCaseSensitive(o, "hlsHevcOk") || cJSON_GetObjectItemCaseSensitive(o, "dv81Hls"))) {
    cJSON *n = cJSON_Duplicate(o, 1);
    if (n) { cJSON_DeleteItemFromObjectCaseSensitive(n, "hlsHevcOk"); cJSON_DeleteItemFromObjectCaseSensitive(n, "dv81Hls"); store_set_node("tvCaps2", n); fprintf(stderr, "[best] the local stream's lessons forgotten once: tried again\n"); } }
  store_set("learnedReset", "3");
}
int best_learned(const char *what) {
  learned_reset_once();
  const cJSON *v = cJSON_GetObjectItemCaseSensitive(store_node("tvCaps2"), learned_key(what));
  return cJSON_IsBool(v) ? cJSON_IsTrue(v) : -1;
}
void best_learn(const char *what, int yes) {
  if (best_learned(what) == !!yes) return;
  const cJSON *o = store_node("tvCaps2"); cJSON *n = cJSON_IsObject(o) ? cJSON_Duplicate(o, 1) : cJSON_CreateObject(); if (!n) return;
  cJSON_DeleteItemFromObjectCaseSensitive(n, learned_key(what)); cJSON_AddBoolToObject(n, learned_key(what), yes != 0); store_set_node("tvCaps2", n);
  if (!strcmp(what, "dts") && capsKnown > 0) { caps.dts = yes != 0; revision++; }
  fprintf(stderr, "[best] learned: %s %s\n", what, yes ? "yes" : "no"); best_ctx();
}
/* the TV for the reports ("[ctx] tv ..."): what it can play as probed (maxRes, HDR, Dolby Vision, AV1, TrueHD) and what
   playback taught (DTS, the local stream's HEVC, Dolby Vision through HLS...), with the settings that steer them */
static pthread_mutex_t cfgMu = PTHREAD_MUTEX_INITIALIZER; static char cfgSound[300] = "?", cfgPic[300] = "?"; /* (the TV's model configs on sound and picture; "?" where the platform has none to say) */
void best_tv_configs(char *snd, size_t sc, char *pic, size_t pc) { pthread_mutex_lock(&cfgMu); if (snd) snprintf(snd, sc, "%s", cfgSound); if (pic) snprintf(pic, pc, "%s", cfgPic); pthread_mutex_unlock(&cfgMu); }
void best_ctx(void) { extern void crashrep_ctx(const char *topic, const char *fmt, ...); extern void crashrep_ctx_soft(const char *topic, const char *fmt, ...); extern int best_tv_lacks_dts(void);
  /* always every field, "?" while not known (the owner: every report carries Dolby Vision, DTS and the rest) */
  const TvCaps *c = best_caps(); const char *yn[3] = { "?", "no", "yes" }; TvCaps st;
  if (!c) { const cJSON *o = store_node("tvCaps2"), *m = cJSON_GetObjectItemCaseSensitive(o, "maxRes"); /* (not asked this run yet: what the last probe kept) */
    if (cJSON_IsNumber(m)) { memset(&st, 0, sizeof st); st.maxRes = (int)m->valuedouble; st.hdr = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "hdr")); st.dv = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "dv"));
      st.av1 = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "av1")); st.truehd = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "truehd")); c = &st; } }
  #define YN(k) yn[best_learned(k) + 1]
  char mr[12] = "?"; if (c && c->maxRes > 0) snprintf(mr, sizeof mr, "%d", c->maxRes);
  int dl = best_learned("dts"); const char *dts = dl == 1 ? "plays" : dl == 0 || best_tv_lacks_dts() ? "converted" : "untested";
  crashrep_ctx("tv", "maxRes=%s hdr=%s dv=%s dts=%s truehd=%s av1=%s | dv lessons: 8.1 in HLS %s, 5 in HLS %s, HEVC in HLS %s | dtsMode=%s dv7Convert=%s",
    mr, c ? (c->hdr ? "yes" : "no") : "?", c ? (c->dv ? "yes" : "no") : "?", dts, c ? (c->truehd ? "yes" : "no") : "?", c ? (c->av1 ? "yes" : "no") : "?",
    YN("dv81Hls"), YN("dv5Hls"), YN("hlsHevcOk"), store_get("dtsMode", "auto"), store_get("dv7Convert", "true"));
  { char snd[300], pic[300]; best_tv_configs(snd, sizeof snd, pic, sizeof pic);
    if (!strcmp(snd, "?")) snprintf(snd, sizeof snd, "%.290s", store_get("tvCfgSound", "?")); if (!strcmp(pic, "?")) snprintf(pic, sizeof pic, "%.290s", store_get("tvCfgPic", "?")); /* (kept from the last probe) */
    crashrep_ctx("sink", "the TV's own configs: %s", snd); crashrep_ctx_soft("picture", "the TV's own configs: %.150s \xc2\xb7 no film yet", pic); } /* (sound: DTS, passthrough, ARC/eARC, Atmos... as the TV lists them) */
  #undef YN
}
/* a luna answer read the web's way: anything set and not false counts */
static int truthy(const cJSON *v) { return cJSON_IsTrue(v) || (cJSON_IsNumber(v) && v->valuedouble != 0) || (cJSON_IsString(v) && v->valuestring && *v->valuestring) || cJSON_IsObject(v) || cJSON_IsArray(v); }
__attribute__((weak)) int plat_tv_year(void) { return 0; } /* (a platform that can't say: 0, unknown) */
static int webos_major(void);
/* #43: LG dropped DTS again in 2025, and those sets play a DTS film's picture with no error (Auto learned "this TV plays
   DTS" from 3 s of silent play, and never converted again). Only where it is sure: webOS 25 or later (release 10+), the
   model's own year 2025 or later (an older set given webOS 25 keeps what it does today), and no config key saying DTS */
int best_tv_lacks_dts(void) { if (webos_major() < 10 || plat_tv_year() < 2025) return 0; const cJSON *n = store_node("tvCaps2"); return !js_bool(n, "dtsCfg", 0); }
static int webos_major(void) { const char *d = plat_device_name(), *p = d ? strstr(d, "webOS ") : NULL; return p ? atoi(p + 6) : 0; }
static void *caps_worker(void *arg) {
  TvCaps c = FALLBACK;
  char *r = plat_luna_call("luna://com.webos.service.tv.systemproperty/getSystemInfo", "{\"keys\":[\"UHD\"]}", 3000);
  cJSON *j = r ? cJSON_Parse(r) : NULL; free(r); const cJSON *u = cJSON_GetObjectItemCaseSensitive(j, "UHD");
  if (cJSON_IsTrue(u) || (cJSON_IsString(u) && !strcmp(u->valuestring, "true"))) c.maxRes = 2160;
  int sure = cJSON_IsBool(u) || (cJSON_IsString(u) && (!strcmp(u->valuestring, "true") || !strcmp(u->valuestring, "false"))); cJSON_Delete(j);
  if (!sure) { int lines = plat_panel_lines(); if (lines >= 2160) { c.maxRes = 2160; sure = 1; } /* the service refused or kept quiet: the panel as SDL sees it */
    fprintf(stderr, "[best] no answer on the panel from the TV: %d lines from SDL; asked again next start\n", lines); }
  r = plat_luna_call("luna://com.webos.service.config/getConfigs", "{\"configNames\":[\"tv.model.supportHDR\",\"tv.model.supportDolbyVisionHDR\"]}", 3000);
  j = r ? cJSON_Parse(r) : NULL; free(r); const cJSON *k = cJSON_GetObjectItemCaseSensitive(j, "configs");
  c.hdr = truthy(cJSON_GetObjectItemCaseSensitive(k, "tv.model.supportHDR")); c.dv = truthy(cJSON_GetObjectItemCaseSensitive(k, "tv.model.supportDolbyVisionHDR")); cJSON_Delete(j);
  /* The codecs: the TV's media engine has no query for them (the web asked its browser's canPlayType):
     - DTS: LG decoded it up to the 2019 sets, dropped it in 2020-2022, brought it back on some 2023/24 models only
       and dropped it again in 2025, so the release says nothing. A config key naming DTS is taken where the
       firmware has one (dtsCfg); what playback shows (best_learn) wins over it, and the player tries the TV's own
       decoder while nothing is known.
     - AV1: decoded from the 2020 sets on (webOS 5+), the 4K panels at least; earlier sets have no AV1 at all.
     - TrueHD: these TVs only pass it through to an eARC receiver and are silent without one: never counted.
     A wrong "no" only costs a little score; a wrong "yes" would pick a stream that plays without sound or
     picture, so every doubt is a no. */
  int v = webos_major(), dtsCfg = -1;
  c.dts = 0; c.av1 = v >= 6 || (v == 5 && c.maxRes == 2160); c.truehd = 0;
  r = plat_luna_call("luna://com.webos.service.config/getConfigs", "{\"configNames\":[\"tv.model.*\"]}", 3000);
  j = r ? cJSON_Parse(r) : NULL; free(r); k = cJSON_GetObjectItemCaseSensitive(j, "configs");
  { /* the TV's own word on its sound and picture (its model configs, as they are: never a guess), for the reports */
    char a[300] = "", pi[300] = ""; size_t al = 0, pl = 0; const cJSON *e;
    if (cJSON_IsObject(k)) cJSON_ArrayForEach(e, k) { if (!e->string || !(cJSON_IsBool(e) || cJSON_IsNumber(e) || cJSON_IsString(e))) continue;
      char lk[96]; size_t q = 0; for (; e->string[q] && q + 1 < sizeof lk; q++) lk[q] = (char)(e->string[q] >= 'A' && e->string[q] <= 'Z' ? e->string[q] + 32 : e->string[q]); lk[q] = 0;
      const char *nm = e->string; if (!strncmp(nm, "tv.model.", 9)) nm += 9; if (!strncmp(nm, "support", 7) && nm[7]) nm += 7; /* (tv.model.supportDTS: "DTS") */
      char v[24]; if (cJSON_IsBool(e)) snprintf(v, sizeof v, "%s", cJSON_IsTrue(e) ? "yes" : "no"); else if (cJSON_IsNumber(e)) snprintf(v, sizeof v, "%g", e->valuedouble); else snprintf(v, sizeof v, "%.20s", e->valuestring);
      int snd = strstr(lk, "dts") || strstr(lk, "dolbyaudio") || strstr(lk, "atmos") || strstr(lk, "arc") || strstr(lk, "spdif") || strstr(lk, "passthrough") || strstr(lk, "ac4") || strstr(lk, "truehd") || strstr(lk, "soundbar") || strstr(lk, "optical") || strstr(lk, "ddp");
      int pic = !snd && (strstr(lk, "dolbyvision") || strstr(lk, "hdr") || strstr(lk, "hlg") || strstr(lk, "dovi") || strstr(lk, "technicolor"));
      char *b = snd ? a : pic ? pi : NULL; size_t *bl = snd ? &al : &pl; if (!b) continue;
      int w = snprintf(b + *bl, 300 - *bl, "%s%s=%s", *bl ? " " : "", nm, v); if (w > 0 && *bl + (size_t)w < 300) *bl += (size_t)w; else b[*bl] = 0; }
    pthread_mutex_lock(&cfgMu); snprintf(cfgSound, sizeof cfgSound, "%s", cJSON_IsObject(k) ? (al ? a : "none listed") : "?"); snprintf(cfgPic, sizeof cfgPic, "%s", cJSON_IsObject(k) ? (pl ? pi : "none listed") : "?"); pthread_mutex_unlock(&cfgMu); }
  if (cJSON_IsObject(k)) { const cJSON *e; cJSON_ArrayForEach(e, k) { if (!e->string || !cJSON_IsBool(e)) continue; /* tv.model.supportDTS and the like, on firmware that has one */
      char lk[96]; size_t q = 0; for (; e->string[q] && q + 1 < sizeof lk; q++) lk[q] = (char)(e->string[q] >= 'A' && e->string[q] <= 'Z' ? e->string[q] + 32 : e->string[q]); lk[q] = 0;
      if (strstr(lk, "dts") && !strstr(lk, "pass") && !strstr(lk, "spdif")) { dtsCfg = cJSON_IsTrue(e); fprintf(stderr, "[best] the TV's config: %s %s\n", e->string, dtsCfg ? "true" : "false"); }
      if ((strstr(lk, "uhd") || strstr(lk, "4k") || strstr(lk, "2160")) && cJSON_IsTrue(e)) { c.maxRes = 2160; sure = 1; } } }
  cJSON_Delete(j);
  if (!sure && c.maxRes < 2160 && (c.dv || arg)) { c.maxRes = 2160; fprintf(stderr, "[best] panel UHD unconfirmed by Luna/SDL: keeping 2160p for max quality\n"); }
  c.dts = dtsCfg == 1; /* what playback learned is applied on the main thread (caps_landed) */
  const char *ov = getenv("SB_TVCAPS"); /* testing: SB_TVCAPS="maxRes=2160,hdr=1,dv=1,av1=0,dts=1,truehd=0" */
  if (ov) { int x; const char *p;
    if ((p = strstr(ov, "maxRes=")) && sscanf(p + 7, "%d", &x) == 1) c.maxRes = x; if ((p = strstr(ov, "hdr=")) && sscanf(p + 4, "%d", &x) == 1) c.hdr = x; if ((p = strstr(ov, "dv=")) && sscanf(p + 3, "%d", &x) == 1) c.dv = x;
    if ((p = strstr(ov, "av1=")) && sscanf(p + 4, "%d", &x) == 1) c.av1 = x; if ((p = strstr(ov, "dts=")) && sscanf(p + 4, "%d", &x) == 1) c.dts = x; if ((p = strstr(ov, "truehd=")) && sscanf(p + 7, "%d", &x) == 1) c.truehd = x; }
  fprintf(stderr, "[best] TV: %dp, HDR %d, Dolby Vision %d, AV1 %d, DTS %d, TrueHD %d (webOS %d)\n", c.maxRes, c.hdr, c.dv, c.av1, c.dts, c.truehd, v);
  pthread_mutex_lock(&mailMu); mail.caps = c; mail.capsSure = sure; mail.dtsCfg = dtsCfg; mail.capsReady = 1; pthread_mutex_unlock(&mailMu);
  return NULL;
}
void best_caps_probe(void (*cb)(const TvCaps *c, void *ud), void *ud) {
  if (best_caps()) { if (cb) cb(&caps, ud); return; }
  if (cb && nCapsWaits < 8) { capsWaits[nCapsWaits].cb = cb; capsWaits[nCapsWaits].ud = ud; nCapsWaits++; }
  if (capsAsking) return;
  (void)plat_tv_year(); /* (#43: the model asked now, on this thread, so its year is known before the first film) */
  capsAsking = 1; pthread_t t;
  void *allowUhd = best_max_quality() ? &capsAsking : NULL;
  if (pthread_create(&t, NULL, caps_worker, allowUhd)) {
    pthread_mutex_lock(&mailMu); mail.caps = FALLBACK; mail.capsSure = 0; mail.dtsCfg = -1; mail.capsReady = 1; pthread_mutex_unlock(&mailMu);
    return;
  }
  pthread_detach(t);
}
static void caps_landed(const TvCaps *c, int sure, int dtsCfg) {
  revision++; panelVerified = sure;
  caps = *c; capsKnown = 1; capsAsking = 0;
  { char snd[300], pic[300]; best_tv_configs(snd, sizeof snd, pic, sizeof pic); if (strcmp(snd, "?")) store_set("tvCfgSound", snd); if (strcmp(pic, "?")) store_set("tvCfgPic", pic); } /* (the reports' sink and picture lines, the next starts too) */
  if (best_learned("dts") >= 0) caps.dts = best_learned("dts"); /* learned while the worker asked */
  if (sure) { /* kept only when the TV answered: a guess serves this run only */
  cJSON *n = cJSON_CreateObject(); cJSON_AddNumberToObject(n, "maxRes", c->maxRes); cJSON_AddBoolToObject(n, "hdr", c->hdr); cJSON_AddBoolToObject(n, "dv", c->dv);
  cJSON_AddBoolToObject(n, "av1", c->av1); cJSON_AddBoolToObject(n, "truehd", c->truehd); if (dtsCfg >= 0) cJSON_AddBoolToObject(n, "dtsCfg", dtsCfg);
  static const char *const KEEP[] = { "dtsLearned", "hlsHevcOk", "dv81Hls", "dv5Hls" }; /* what playback taught stays */
  for (int i = 0; i < 4; i++) { int v = best_learned(KEEP[i]); if (v >= 0) cJSON_AddBoolToObject(n, KEEP[i], v); }
  { const cJSON *o = store_node("tvCaps2"); static const char *const RK[] = { "refAv1", "refHevc10", "refDv", "ref4k", "refHdr" }; for (int i = 0; i < 5; i++) { double v = js_num(o, RK[i], 0); if (v > 0) cJSON_AddNumberToObject(n, RK[i], v); } } /* (and the refusals counted) */
  store_set_node("tvCaps2", n); }
  best_ctx();
  int nw = nCapsWaits; CapsWait w[8]; memcpy(w, capsWaits, sizeof w); nCapsWaits = 0;
  for (int i = 0; i < nw; i++) w[i].cb(&caps, w[i].ud);
}

/* ---- the line: six downloads at once for 7 s, the first second left out (connections still opening) ---------- */
/* Cloudflare's test server answers 429 to a download of 10 MB or more (since 2026-11; 50 MB was asked before and
   every answer was refused): pieces under that, one after another, and six at once so the moment between two pieces
   (a new connection) is covered by the others; a refusal halves the piece (down to 1 MB) in case the limit moves
   again, and a worker refused four times stops instead of asking on. Only a 2xx answer's bytes count. A line well
   past what streams need (some hundreds of Mbps) may read a little low from those new connections; no pick changes. */
#define SPEED_BASE "https://speed.cloudflare.com/__down?bytes="
#define SPEED_PIECE 9500000
#define SPEED_WORKERS 6
#define WARM_MS 1000
#define END_MS 7000
static struct { _Atomic int stop; Uint32 t0; long long bytes; pthread_mutex_t mu; _Atomic int piece, refused; } SP = { 0, 0, 0, PTHREAD_MUTEX_INITIALIZER, SPEED_PIECE, 0 };
static int speedBusy; static double speedAt; static void (*speedCb)(int, double, void *); static void *speedUd; static _Atomic int speedDropped;
typedef struct { long long got; } SpeedRun; /* one piece's bytes, taken back if it did not answer 2xx */
static int speed_sink(const unsigned char *p, size_t n, void *ud) {
  (void)p; Uint32 el = SDL_GetTicks() - SP.t0;
  if (SP.stop || el >= END_MS) return 0;
  if (n && el >= WARM_MS) { ((SpeedRun *)ud)->got += (long long)n; pthread_mutex_lock(&SP.mu); SP.bytes += (long long)n; pthread_mutex_unlock(&SP.mu); } /* (live, for the number shown meanwhile) */
  return 1;
}
static void *speed_one(void *arg) {
  (void)arg; int refused = 0;
  for (;;) { Uint32 el = SDL_GetTicks() - SP.t0; if (SP.stop || el >= END_MS) break;
    char url[96]; snprintf(url, sizeof url, SPEED_BASE "%d", SP.piece); SpeedRun r = { 0 };
    int st = net_stream_sync(url, (int)(END_MS - el) + 300, speed_sink, &r);
    if (st == 0 || st >= 300) { pthread_mutex_lock(&SP.mu); SP.bytes -= r.got; pthread_mutex_unlock(&SP.mu); } /* an answer that is not a 2xx: its bytes (an error page) taken back (stopped at the end or cut off: real bytes, kept) */
    if (st >= 400) { pthread_mutex_lock(&SP.mu); if (SP.piece > 1000000) SP.piece /= 2; pthread_mutex_unlock(&SP.mu); SP.refused = st; if (++refused >= 4) break; SDL_Delay(150); } /* refused: a smaller piece */
    el = SDL_GetTicks() - SP.t0; if (st == 0 || st == -1 || SP.stop || el >= END_MS - 300) break; } /* a piece done early: the next */
  return NULL;
}
static void *speed_boss(void *arg) {
  (void)arg; pthread_t w[SPEED_WORKERS]; int nw = 0;
  for (int i = 0; i < SPEED_WORKERS; i++) if (!pthread_create(&w[nw], NULL, speed_one, NULL)) nw++;
  while (!SP.stop && SDL_GetTicks() - SP.t0 < END_MS) SDL_Delay(20);
  Uint32 now = SDL_GetTicks(); SP.stop = 1;
  for (int i = 0; i < nw; i++) pthread_join(w[i], NULL);
  double secs = fmax(0.5, ((double)((now - SP.t0) < END_MS ? (now - SP.t0) : END_MS) - WARM_MS) / 1000), mbps = floor(SP.bytes * 8 / secs / 1e5 + 0.5) / 10;
  fprintf(stderr, "[best] speed: %.1f Mbps (%lld bytes in %.1f s, pieces of %.1f MB)%s%s\n", mbps, SP.bytes, secs, SP.piece / 1e6, speedDropped ? ", cancelled" : "", SP.refused ? ", the test server refused some" : "");
  if (SP.refused) fprintf(stderr, "[best] speed: the test server answered %d\n", SP.refused);
  pthread_mutex_lock(&mailMu); mail.speedOk = SP.bytes > 0 && mbps > 0; mail.mbps = mbps; mail.speedReady = 1; pthread_mutex_unlock(&mailMu);
  return NULL;
}
double best_speed_live(void) { /* the speed so far, once the first second has passed */
  if (!speedBusy) return 0; Uint32 el = SDL_GetTicks() - SP.t0; if (el < WARM_MS + 400) return 0; if (el > END_MS) el = END_MS;
  pthread_mutex_lock(&SP.mu); long long by = SP.bytes; pthread_mutex_unlock(&SP.mu); return by * 8.0 / ((el - WARM_MS) / 1000.0) / 1e6; }
static int probing, probeStop;
static double now_ms(void) { return (double)time(NULL) * 1000; }
double best_net_mbps(void) {
  double rate = atof(store_get("netMbps", "0"));
  return probe_fresh(rate, atof(store_get("netAt", "0")), now_ms()) ? rate : 0;
}
static void remember_speed(double rate) {
  char b[32]; snprintf(b, sizeof b, "%.1f", rate);
  store_set("netMbps", b);
  snprintf(b, sizeof b, "%.0f", now_ms()); store_set("netAt", b);
  revision++;
}
static int probe_sink(const unsigned char *data, size_t n, void *ctx) {
  LinkProbe *p = ctx;
  if (__atomic_load_n(&probeStop, __ATOMIC_RELAXED) || n > PROBE_SIZE - p->bytes) return 0;
  if (data && n) probe_chunk(p, (unsigned)n, SDL_GetTicks());
  return 1;
}
static void *probe_worker(void *arg) {
  (void)arg;
  plat_thread_background(5);
  LinkProbe p = {0};
  char url[100]; snprintf(url, sizeof url, SPEED_BASE "%u", PROBE_SIZE);
  int status = net_stream_sync(url, 10000, probe_sink, &p);
  pthread_mutex_lock(&mailMu);
  mail.probe = probe_result(&p, status); mail.probeReady = 1;
  pthread_mutex_unlock(&mailMu);
  return NULL;
}
void best_playback_start(void) {
  if (probing) __atomic_store_n(&probeStop, 1, __ATOMIC_RELAXED);
}
void best_pause_probes(int pause) {
  if (!pause) return;
  best_playback_start();
  best_speed_cancel();
}
void best_startup(void) {
#ifdef SB_WEBOS
  best_caps_probe(NULL, NULL);
  if (best_net_mbps() || speedBusy || probing) return;
  double now = now_ms(), last = atof(store_get("netAttempt", "0"));
  if (last > 0 && last <= now && now - last < 3600000.) return;
  pthread_t t;
  __atomic_store_n(&probeStop, 0, __ATOMIC_RELAXED);
  if (!pthread_create(&t, NULL, probe_worker, NULL)) { probing = 1; pthread_detach(t); }
#endif
}
int best_speed_busy(void) { return speedBusy; }
double best_speed_since(void) { return speedBusy ? app_now() - speedAt : -1; }
void best_speed_run(void (*cb)(int, double, void *), void *ud) {
  if (speedBusy) return;
  best_playback_start();
  speedBusy = 1; speedAt = app_now(); speedCb = cb; speedUd = ud; speedDropped = 0;
  SP.stop = 0; SP.bytes = 0; SP.piece = SPEED_PIECE; SP.refused = 0; SP.t0 = SDL_GetTicks();
  pthread_t t; if (pthread_create(&t, NULL, speed_boss, NULL)) { speedBusy = 0; if (cb) cb(0, 0, ud); return; } pthread_detach(t);
}
void best_speed_cancel(void) { if (!speedBusy) return; speedDropped = 1; SP.stop = 1; }
static void speed_landed(int ok, double mbps) {
  speedBusy = 0; if (speedDropped) return;
  if (ok) remember_speed(mbps);
  if (speedCb) speedCb(ok, mbps, speedUd);
}

/* ---- choosing for Play ------------------------------------------------------------------------------- */
/* Quick Start can take a suitable direct source after 1.25 s. All answered: chosen at once; some
   still answering: up to 10 s for them all (most answer in 1-3 s), then the best of what came; with nothing usable
   by then, the first usable one that comes, up to 30 s. One quiet line says what it waits for. */
static unsigned long long skipped[24]; static int nSkipped;
void best_reset_skips(void) { nSkipped = 0; }
static unsigned long long url_hash(const char *u) { unsigned long long h = 1469598103934665603ull; for (; *u; u++) { h ^= (unsigned char)*u; h *= 1099511628211ull; } return h; }
void best_skip(const char *url) { if (url && *url) skipped[nSkipped++ % 24] = url_hash(url); }
static int was_skipped(const Stream *s) { unsigned long long h = url_hash(s->url); for (int i = 0; i < nSkipped && i < 24; i++) if (skipped[i] == h) return 1; return 0; }
static struct { unsigned tok; int on, done, fin, wait, said3, t12, t30, dur; int quick, evaluated; double t0; char type[16], vid[SB_VID]; Stream *all; int n, cap; BestStatusCb status; BestDoneCb cb; void *ud; } F;
static void flow_end(void) { F.on = 0; free(F.all); F.all = NULL; F.n = F.cap = 0; }
static void say(void) {
  if (!F.on || F.fin || !F.status) return; int slow = F.wait > 0 && app_now() - F.t0 > 2.8; char t[256], n[16]; /* only when it takes a while: some addons are slow */
  size_t k = snprintf(t, sizeof t, "%s", T("Choosing the best stream"));
  if (F.n) { snprintf(n, sizeof n, "%d", F.n); k += snprintf(t + k, sizeof t - k, "  \xc2\xb7  %s", T1("{n} found", "n", n)); }
  if (slow && k < sizeof t) { snprintf(n, sizeof n, "%d", F.wait); snprintf(t + k, sizeof t - k, "  \xc2\xb7  %s", F.wait == 1 ? T("waiting for 1 addon") : T1("waiting for {n} addons", "n", n)); }
  F.status(t, F.ud);
}
static void decide(int force) {
  if (!F.on || F.fin) return;
  double el = app_now() - F.t0;
  /* Addon lookup and TV probing run together. Allow a bounded cold probe. */
  if ((!best_caps() || probing) && el < 3) return;
  int early = !F.done && !force && el < 10;
  if (early && (!F.quick || el < (save_data() ? 2.5 : 1.25) || F.n == F.evaluated)) return;
  F.evaluated = F.n;
  const Stream **l = F.n ? malloc(F.n * sizeof *l) : NULL;
  if (F.n && !l) {
    BestDoneCb cb = F.cb;
    void *ud = F.ud;
    flow_end();
    if (cb) cb(NULL, NULL, ud);
    return;
  }
  int nl = 0; for (int i = 0; i < F.n; i++) if (!was_skipped(&F.all[i])) l[nl++] = &F.all[i]; /* never one that just failed */
  BestRate r; const Stream *b = best_pick(l, nl, F.dur, NULL, -1, &r); free(l);
  if (early) {
    if (!b || b->p2p || r.nodec || r.mute || ((smart_quality() || save_data()) && !r.knownSize)) return;
    const TvCaps *capsNow = best_caps();
    if (!capsNow || !capsNow->maxRes) return;
    char label[2048];
    best_stream_info(b, label, sizeof label);
    if (res_n(best_res_of(label)) != capsNow->maxRes) return;
    if ((save_data() || smart_quality() || best_net_mbps() > 0) && r.need * direct_margin() > r.cap) return;
    if (save_data() && r.need > (capsNow->maxRes >= 2160 ? 24 : 10)) return;
  }
  if (!b) { if (!F.done && !force && el < 30) return; F.fin = 1; BestDoneCb cb = F.cb; void *ud = F.ud; fprintf(stderr, "[best] nothing suits this TV (%d streams)\n", F.n); flow_end(); if (cb) cb(NULL, NULL, ud); return; }
  fprintf(stderr, "[best] selected in %.2f s (%d sources, %d pending)\n", el, F.n, F.wait);
  F.fin = 1; char info[2048]; best_stream_info(b, info, sizeof info); if (strlen(info) > 160) info[160] = 0; fprintf(stderr, "[best] %s | %s\n", r.sum, info);
  if (F.status) F.status(r.sum, F.ud);
  Stream pick = *b; r.s = &pick; BestDoneCb cb = F.cb; void *ud = F.ud; flow_end(); if (cb) cb(&pick, &r, ud);
}
static void on_part(StreamGroup *g, int gi, void *ud) {
  (void)gi;
  if (F.on && !F.fin && (unsigned)(uintptr_t)ud == F.tok) {
    if (F.n + g->n > F.cap) {
      int nc = (F.n + g->n) * 2;
      Stream *na = realloc(F.all, (size_t)nc * sizeof *F.all);
      if (na) { F.all = na; F.cap = nc; }
    }
    if (F.n + g->n <= F.cap) { memcpy(F.all + F.n, g->items, g->n * sizeof *g->items); F.n += g->n; }
    say(); decide(0);
  }
  free(g->items); /* the part's streams belong to whoever receives them */
}
static void on_ans(int pending, int count, void *ud) { (void)count; if ((unsigned)(uintptr_t)ud != F.tok) return; F.wait = pending; say(); }
static void on_done(int total, void *ud) { (void)total; if ((unsigned)(uintptr_t)ud != F.tok || !F.on) return; F.done = 1; decide(1); }
static void on_caps(const TvCaps *c, void *ud) {
  (void)c;
  if (!F.on || (unsigned)(uintptr_t)ud != F.tok) return;
  F.evaluated = 0;
  if (F.done) decide(1);
}
unsigned best_choose(const char *type, const char *vid, int durMin, BestStatusCb status, BestDoneCb done, void *ud) {
  static unsigned tokN; flow_end(); memset(&F, 0, sizeof F);
  { const char *au = store_get("defaultAudioTrack", ""), *su = store_get("subsLang", ""); best_set_langs(au, su); } /* the user's audio and subtitle languages, for this choice */
  F.tok = ++tokN; F.on = 1; F.wait = -1; F.t0 = app_now(); F.dur = durMin > 0 ? durMin : 100; F.status = status; F.cb = done; F.ud = ud;
  snprintf(F.type, sizeof F.type, "%s", type); snprintf(F.vid, sizeof F.vid, "%s", vid);
  unsigned tok = F.tok; say();
  F.quick = strcmp(store_get("sourceStart", "quick"), "full") != 0;
  best_caps_probe(on_caps, (void *)(uintptr_t)tok);
  sb_streams_ex(F.type, F.vid, on_part, on_done, on_ans, (void *)(uintptr_t)tok);
  return F.on && F.tok == tok ? tok : 0;
}
void best_choose_cancel(unsigned tok) { if (F.on && F.tok == tok) flow_end(); }

void best_tick(void) {
  static unsigned frame; if (frame == app_frame() && frame) return; frame = app_frame(); /* safe to call from more than one place */
  int cr = 0, csure = 0, ccfg = -1, sr = 0, sok = 0; TvCaps c; double mb = 0;
  pthread_mutex_lock(&mailMu); if (mail.capsReady) { cr = 1; c = mail.caps; csure = mail.capsSure; ccfg = mail.dtsCfg; mail.capsReady = 0; } if (mail.speedReady) { sr = 1; sok = mail.speedOk; mb = mail.mbps; mail.speedReady = 0; } pthread_mutex_unlock(&mailMu);
  if (probing) {
    pthread_mutex_lock(&mailMu);
    int ready = mail.probeReady; double rate = mail.probe; mail.probeReady = 0;
    pthread_mutex_unlock(&mailMu);
    if (ready) {
      probing = 0;
      if (!__atomic_load_n(&probeStop, __ATOMIC_RELAXED)) {
        if (rate > 0) remember_speed(rate);
        else { char b[32]; snprintf(b, sizeof b, "%.0f", now_ms()); store_set("netAttempt", b); }
      }
    }
  }
  if (cr) caps_landed(&c, csure, ccfg);
  if (sr) speed_landed(sok, mb);
  if (F.on) { double el = app_now() - F.t0;
    if (!F.said3 && el >= 3) { F.said3 = 1; say(); }
    if (F.done || (F.quick && F.n != F.evaluated && el >= 1.25 && el < 10)) decide(0);
    if (F.on && !F.t12 && el >= 10.1) { F.t12 = 1; decide(0); }
    if (F.on && !F.t30 && el >= 30.1) { F.t30 = 1; decide(1); } }
}
#endif

/* ---- formats this TV refused (see best.h) ---- */
#ifndef SB_BEST_PURE
static const char *const FMT_KEY[5] = { "refAv1", "refHevc10", "refDv", "ref4k", "refHdr" };
#endif
static int fmt_bit(int fmt) { for (int i = 0; i < 5; i++) if (fmt == 1 << i) return i; return -1; }
const char *best_fmt_word(int fmt) { static const char *const W[5] = { "AV1", "HEVC 10-bit", "Dolby Vision", "4K", "HDR" }; int b = fmt_bit(fmt); return b >= 0 ? W[b] : "?"; }
int best_fmt_of(const char *label) {
  char l[2048]; lower(label ? label : "", l, sizeof l); blank(l, "._-[]()"); int f = 0;
  int ten = has_word(l, "10bit") || strstr(l, "10 bit") != NULL, hevc = has_word(l, "x265") || has_word(l, "hevc") || has_word(l, "h265") || strstr(l, "h 265") != NULL;
  if (has_word(l, "av1")) f |= FMT_AV1;
  if (hevc && ten) f |= FMT_HEVC10;
  if (has_word(l, "dv") || has_word(l, "dovi") || has_word(l, "dolby vision")) f |= FMT_DV;
  if (has_word(l, "hdr") || has_word(l, "hdr10") || strstr(l, "hdr10+") || has_word(l, "hlg")) f |= FMT_HDR;
  { const char *r = best_res_of(label ? label : ""); if (r && !strcmp(r, "4K")) f |= FMT_4K; }
  return f; }
/* the likeliest cause, the rarest support first: AV1, Dolby Vision with no HDR to fall back on, HEVC 10-bit, HDR, 4K */
int best_fmt_blame(const char *label) { int f = best_fmt_of(label);
  if (f & FMT_AV1) return FMT_AV1; if ((f & FMT_DV) && !(f & FMT_HDR)) return FMT_DV; if (f & FMT_HEVC10) return FMT_HEVC10; if (f & FMT_HDR) return FMT_HDR; if (f & FMT_4K) return FMT_4K; return 0; }
#ifndef SB_BEST_PURE
static int fmt_count(int b) { return (int)js_num(store_node("tvCaps2"), FMT_KEY[b], 0); }
static void fmt_set(int b, int v) { const cJSON *o = store_node("tvCaps2"); cJSON *n = cJSON_IsObject(o) ? cJSON_Duplicate(o, 1) : cJSON_CreateObject(); if (!n) return;
  cJSON_DeleteItemFromObjectCaseSensitive(n, FMT_KEY[b]); if (v > 0) cJSON_AddNumberToObject(n, FMT_KEY[b], v); store_set_node("tvCaps2", n); capsKnown = -1; revision++; } /* (the caps read again with it) */
int best_fmt_avoided(int fmt) { int b = fmt_bit(fmt); return b >= 0 && fmt_count(b) >= 2; }
void best_fmt_refused(int fmt) { int b = fmt_bit(fmt); if (b < 0) return; int v = fmt_count(b) + 1; fmt_set(b, v);
  fprintf(stderr, "[best] the TV refused %s (%d time%s)%s\n", best_fmt_word(fmt), v, v == 1 ? "" : "s", v == 2 ? ": avoided from now on" : ""); }
void best_fmt_played(int fmts) { for (int b = 0; b < 5; b++) if ((fmts & (1 << b)) && fmt_count(b) > 0) { fmt_set(b, 0); fprintf(stderr, "[best] %s played: its refusals forgotten\n", best_fmt_word(1 << b)); } }
#else
int best_fmt_avoided(int fmt) { (void)fmt; return 0; } /* (the scoring test: nothing learned) */
void best_fmt_refused(int fmt) { (void)fmt; }
void best_fmt_played(int fmts) { (void)fmts; }
#endif
