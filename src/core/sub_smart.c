#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "core/sub_smart.h"
#include "core/subs.h"
#include <ctype.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static const sba_api *g_sba = NULL;
static void *g_lib = NULL;
static void *g_vad = NULL;
static void *g_asr = NULL;
static int g_tried_lib = 0;
static char g_asset_dir[512] = "";
static char g_exe_dir[512] = "";
static char g_vad_path[768] = "";
static char g_asr_path[768] = "";

static int file_exists(const char *p) {
  if (!p || !*p) return 0;
  FILE *f = fopen(p, "rb");
  if (!f) return 0;
  fclose(f);
  return 1;
}

static void probe_models_locked(void) {
  const char *env_v = getenv("SB_VAD_MODEL");
  const char *env_a = getenv("SB_ASR_MODEL");
  if (env_v && file_exists(env_v)) snprintf(g_vad_path, sizeof g_vad_path, "%s", env_v);
  if (env_a && file_exists(env_a)) snprintf(g_asr_path, sizeof g_asr_path, "%s", env_a);

  const char *roots[4] = { g_asset_dir, ".", "..", "assets" };
  const char *rels_v[3] = {
    "ultimate/models/ggml-silero-v6.2.0.bin",
    "models/ggml-silero-v6.2.0.bin",
    "ggml-silero-v6.2.0.bin"
  };
  const char *rels_a[3] = {
    "ultimate/models/ggml-tiny-q5_1.bin",
    "models/ggml-tiny-q5_1.bin",
    "ggml-tiny-q5_1.bin"
  };
  for (int r = 0; r < 4 && !g_vad_path[0]; r++) {
    if (!roots[r][0]) continue;
    for (int k = 0; k < 3; k++) {
      char buf[768];
      snprintf(buf, sizeof buf, "%s/%s", roots[r], rels_v[k]);
      if (file_exists(buf)) { snprintf(g_vad_path, sizeof g_vad_path, "%s", buf); break; }
    }
  }
  for (int r = 0; r < 4 && !g_asr_path[0]; r++) {
    if (!roots[r][0]) continue;
    for (int k = 0; k < 3; k++) {
      char buf[768];
      snprintf(buf, sizeof buf, "%s/%s", roots[r], rels_a[k]);
      if (file_exists(buf)) { snprintf(g_asr_path, sizeof g_asr_path, "%s", buf); break; }
    }
  }
}

static void load_lib_locked(void) {
  if (g_tried_lib) return;
  g_tried_lib = 1;
  const char *env_l = getenv("SB_ASR_LIB");
  const char *cands[6] = {
    env_l,
#ifdef _WIN32
    "libsbasr.dll",
    "build/ultimate-host/libsbasr.dll",
    "../build/ultimate-host/libsbasr.dll",
    "../../build/ultimate-host/libsbasr.dll",
    NULL
#else
    "libsbasr.so",
    "./libsbasr.so",
    "/usr/lib/libsbasr.so",
    NULL,
    NULL
#endif
  };
  char exe_lib[768] = "";
  if (g_exe_dir[0]) {
#ifdef _WIN32
    snprintf(exe_lib, sizeof exe_lib, "%slibsbasr.dll", g_exe_dir);
#else
    snprintf(exe_lib, sizeof exe_lib, "%slibsbasr.so", g_exe_dir);
#endif
  }
  char asset_lib[768] = "";
  if (g_asset_dir[0]) {
#ifdef _WIN32
    snprintf(asset_lib, sizeof asset_lib, "%s/../libsbasr.dll", g_asset_dir);
#else
    snprintf(asset_lib, sizeof asset_lib, "%s/../lib/libsbasr.so", g_asset_dir);
#endif
  }

  for (int i = 0; i < 8; i++) {
    const char *p = i == 6 ? (exe_lib[0] ? exe_lib : NULL) : i == 7 ? (asset_lib[0] ? asset_lib : NULL) : cands[i];
    if (!p || !*p) continue;
#ifdef _WIN32
    HMODULE h = LoadLibraryA(p);
    if (h) {
      typedef const sba_api *(*get_fn)(void);
      get_fn fn = (get_fn)GetProcAddress(h, "sba_get");
      const sba_api *api = fn ? fn() : NULL;
      if (api && api->api && api->api() == SBA_API_VERSION) {
        g_lib = (void *)h;
        g_sba = api;
        break;
      }
      FreeLibrary(h);
    }
#else
    void *h = dlopen(p, RTLD_LAZY | RTLD_LOCAL);
    if (h) {
      typedef const sba_api *(*get_fn)(void);
      get_fn fn = (get_fn)dlsym(h, "sba_get");
      const sba_api *api = fn ? fn() : NULL;
      if (api && api->api && api->api() == SBA_API_VERSION) {
        g_lib = h;
        g_sba = api;
        break;
      }
      dlclose(h);
    }
#endif
  }
}

void smart_init_paths(const char *asset_dir, const char *exe_dir) {
  pthread_mutex_lock(&g_mu);
  if (asset_dir && *asset_dir) {
    snprintf(g_asset_dir, sizeof g_asset_dir, "%s", asset_dir);
    g_vad_path[0] = 0;
    g_asr_path[0] = 0;
  }
  if (exe_dir && *exe_dir) {
    snprintf(g_exe_dir, sizeof g_exe_dir, "%s", exe_dir);
    g_tried_lib = 0;
  }
  load_lib_locked();
  probe_models_locked();
  pthread_mutex_unlock(&g_mu);
}

void smart_init(const char *asset_dir) {
  smart_init_paths(asset_dir, NULL);
}

const sba_api *smart_sba_get(void) {
  pthread_mutex_lock(&g_mu);
  load_lib_locked();
  const sba_api *r = g_sba;
  pthread_mutex_unlock(&g_mu);
  return r;
}

int smart_vad_available(void) {
  pthread_mutex_lock(&g_mu);
  load_lib_locked();
  probe_models_locked();
  int ok = g_sba != NULL && g_vad_path[0] != 0;
  pthread_mutex_unlock(&g_mu);
  return ok;
}

int smart_asr_available(void) {
  pthread_mutex_lock(&g_mu);
  load_lib_locked();
  probe_models_locked();
  int ok = g_sba != NULL && g_asr_path[0] != 0;
  pthread_mutex_unlock(&g_mu);
  return ok;
}

void smart_release_models(void) {
  pthread_mutex_lock(&g_mu);
  if (g_sba && g_vad) { g_sba->vad_close(g_vad); g_vad = NULL; }
  if (g_sba && g_asr) { g_sba->asr_close(g_asr); g_asr = NULL; }
  pthread_mutex_unlock(&g_mu);
}

static void *ensure_vad(void) {
  pthread_mutex_lock(&g_mu);
  load_lib_locked();
  probe_models_locked();
  if (!g_vad && g_sba && g_vad_path[0]) g_vad = g_sba->vad_open(g_vad_path);
  void *v = g_vad;
  const sba_api *s = g_sba;
  pthread_mutex_unlock(&g_mu);
  return (s && v) ? v : NULL;
}

static void *ensure_asr(void) {
  pthread_mutex_lock(&g_mu);
  load_lib_locked();
  probe_models_locked();
  if (!g_asr && g_sba && g_asr_path[0]) g_asr = g_sba->asr_open(g_asr_path);
  void *a = g_asr;
  const sba_api *s = g_sba;
  pthread_mutex_unlock(&g_mu);
  return (s && a) ? a : NULL;
}

/* ---- language rules ---- */
static void canon_2(const char *in, char out[8]) {
  char k[24] = "";
  out[0] = 0;
  if (!in || !*in) return;
  subs_lang_canon(in, k, sizeof k);
  if (!k[0] || !strcmp(k, "und")) return;
  if (!strcmp(k, "eng") || !strncmp(k, "en", 2)) snprintf(out, 8, "en");
  else if (!strcmp(k, "ara") || !strncmp(k, "ar", 2)) snprintf(out, 8, "ar");
  else if (!strcmp(k, "spa") || !strncmp(k, "es", 2)) snprintf(out, 8, "es");
  else if (!strcmp(k, "fra") || !strcmp(k, "fre") || !strncmp(k, "fr", 2)) snprintf(out, 8, "fr");
  else if (!strcmp(k, "deu") || !strcmp(k, "ger") || !strncmp(k, "de", 2)) snprintf(out, 8, "de");
  else if (!strcmp(k, "ita") || !strncmp(k, "it", 2)) snprintf(out, 8, "it");
  else if (!strcmp(k, "por") || !strncmp(k, "pt", 2) || !strcmp(k, "pob")) snprintf(out, 8, "pt");
  else if (!strcmp(k, "rus") || !strncmp(k, "ru", 2)) snprintf(out, 8, "ru");
  else if (!strcmp(k, "jpn") || !strncmp(k, "ja", 2)) snprintf(out, 8, "ja");
  else if (!strcmp(k, "kor") || !strncmp(k, "ko", 2)) snprintf(out, 8, "ko");
  else if (!strcmp(k, "tur") || !strncmp(k, "tr", 2)) snprintf(out, 8, "tr");
  else if (!strcmp(k, "zho") || !strcmp(k, "chi") || !strncmp(k, "zh", 2)) snprintf(out, 8, "zh");
  else snprintf(out, 8, "%.2s", k);
}

int smart_lang_compatible(const char *audio_lang, const char *sub_lang) {
  char ak[24] = "", sk[24] = "";
  if (audio_lang && *audio_lang) subs_lang_canon(audio_lang, ak, sizeof ak);
  if (sub_lang && *sub_lang) subs_lang_canon(sub_lang, sk, sizeof sk);
  if (!ak[0] || !strcmp(ak, "und") || !sk[0] || !strcmp(sk, "und")) return -1;
  return subs_lang_match(audio_lang, sub_lang) ? 1 : 0;
}

/* ---- Tier 2: Silero VAD ---- */
int smart_vad_analyze(const float *pcm16k, int n_samples, double window_start_s,
                      VoiceWindow *out_win, sba_seg *out_segs, int max_segs, SmartVadStats *out_stats) {
  if (!pcm16k || n_samples <= 0) return -1;
  void *v = ensure_vad();
  const sba_api *sba = smart_sba_get();
  if (!v || !sba) return -1;

  int max_p = (n_samples + SBA_VAD_WINDOW - 1) / SBA_VAD_WINDOW + 4;
  float *probs = (float *)calloc((size_t)max_p, sizeof *probs);
  if (!probs) return -1;
  int np = sba->vad_probs(v, pcm16k, n_samples, probs, max_p);
  if (np < 0) { free(probs); return -1; }

  float sum = 0.0f, mx = 0.0f;
  for (int i = 0; i < np; i++) {
    sum += probs[i];
    if (probs[i] > mx) mx = probs[i];
  }

  if (out_win) {
    memset(out_win, 0, sizeof *out_win);
    out_win->start = window_start_s;
    double dur = (double)n_samples / SBA_SAMPLE_RATE;
    int nb = (int)floor(dur / 0.05);
    if (nb > VOICE_BINS) nb = VOICE_BINS;
    if (nb < 0) nb = 0;
    out_win->n = nb;
    for (int b = 0; b < nb; b++) {
      double bt0 = b * 0.05, bt1 = (b + 1) * 0.05;
      int p0 = (int)floor(bt0 * SBA_SAMPLE_RATE / SBA_VAD_WINDOW);
      int p1 = (int)floor(bt1 * SBA_SAMPLE_RATE / SBA_VAD_WINDOW);
      if (p0 < 0) p0 = 0;
      if (p1 >= np) p1 = np - 1;
      float bp = 0.0f;
      for (int p = p0; p <= p1; p++) if (probs[p] > bp) bp = probs[p];
      out_win->energy[b] = bp;
    }
  }
  free(probs);

  sba_seg tmp_segs[128];
  sba_seg *dst = (out_segs && max_segs > 0) ? out_segs : tmp_segs;
  int cap = (out_segs && max_segs > 0) ? max_segs : 128;
  int ns = sba->vad_segments(v, pcm16k, n_samples, dst, cap, 0.50f);
  if (ns < 0) ns = 0;

  double speech_s = 0.0;
  for (int i = 0; i < ns; i++) {
    dst[i].t0 += window_start_s;
    dst[i].t1 += window_start_s;
    if (dst[i].t1 > dst[i].t0) speech_s += (dst[i].t1 - dst[i].t0);
  }

  if (out_stats) {
    memset(out_stats, 0, sizeof *out_stats);
    out_stats->probs_count = np;
    out_stats->seg_count = ns;
    out_stats->total_sec = (double)n_samples / SBA_SAMPLE_RATE;
    out_stats->speech_sec = speech_s;
    out_stats->speech_ratio = out_stats->total_sec > 0 ? (float)(speech_s / out_stats->total_sec) : 0.0f;
    out_stats->mean_prob = np > 0 ? sum / np : 0.0f;
    out_stats->max_prob = mx;
  }
  return ns;
}

static float score_time_overlap(const sba_seg *segs, int nseg, double win0, double win1,
                                const Cue *cues, int ncues, double factor, double shift, int *matched_out) {
  double inter = 0.0, a_tot = 0.0, c_tot = 0.0;
  int hits = 0;
  for (int i = 0; i < nseg; i++) {
    double s0 = segs[i].t0, s1 = segs[i].t1;
    if (s1 <= s0) continue;
    a_tot += (s1 - s0);
    int hit = 0;
    for (int j = 0; j < ncues; j++) {
      double cs = cues[j].s * factor + shift;
      double ce = cues[j].e * factor + shift;
      if (ce < s0) continue;
      if (cs > s1) break;
      double lo = cs > s0 ? cs : s0;
      double hi = ce < s1 ? ce : s1;
      if (hi > lo) { inter += (hi - lo); hit = 1; }
    }
    if (hit) hits++;
  }
  for (int j = 0; j < ncues; j++) {
    double cs = cues[j].s * factor + shift;
    double ce = cues[j].e * factor + shift;
    if (ce <= win0 || cs >= win1) continue;
    double lo = cs > win0 ? cs : win0;
    double hi = ce < win1 ? ce : win1;
    if (hi > lo) c_tot += (hi - lo);
  }
  if (matched_out) *matched_out = hits;
  if (a_tot <= 0.1 || c_tot <= 0.1) return 0.0f;
  return (float)((2.0 * inter) / (a_tot + c_tot));
}

int smart_vad_match_cues(const sba_seg *vad_segs, int n_vad, double buf_start_s, double buf_dur_s,
                         const Cue *cues, int ncues, SmartAlignResult *out) {
  if (!out) return 0;
  memset(out, 0, sizeof *out);
  out->factor = 1.0;
  if (!vad_segs || n_vad <= 0 || !cues || ncues <= 0 || buf_dur_s <= 1.0) {
    snprintf(out->reason, sizeof out->reason, "No speech segments or cues");
    return 0;
  }
  double sp = 0.0;
  for (int i = 0; i < n_vad; i++) sp += fmax(0.0, vad_segs[i].t1 - vad_segs[i].t0);
  if (sp < 1.0) {
    snprintf(out->reason, sizeof out->reason, "Insufficient speech (music/noise/quiet)");
    return 0;
  }

  double best_d = 0.0; float best_s = 0.0f; int best_hits = 0;
  double win1 = buf_start_s + buf_dur_s;
  for (double d = -30.0; d <= 30.001; d += 0.10) {
    int h = 0;
    float s = score_time_overlap(vad_segs, n_vad, buf_start_s, win1, cues, ncues, 1.0, d, &h);
    if (s > best_s) { best_s = s; best_d = d; best_hits = h; }
  }
  double lo = best_d - 0.15, hi = best_d + 0.15;
  for (double d = lo; d <= hi + 0.001; d += 0.025) {
    int h = 0;
    float s = score_time_overlap(vad_segs, n_vad, buf_start_s, win1, cues, ncues, 1.0, d, &h);
    if (s > best_s) { best_s = s; best_d = d; best_hits = h; }
  }
  /* second-best peak away from best_d */
  float second = 0.0f;
  for (double d = -30.0; d <= 30.001; d += 0.25) {
    if (fabs(d - best_d) < 1.5) continue;
    int h = 0;
    float s = score_time_overlap(vad_segs, n_vad, buf_start_s, win1, cues, ncues, 1.0, d, &h);
    if (s > second) second = s;
  }

  out->shift = fabs(best_d) < 0.02 ? 0.0 : best_d;
  out->score = best_s;
  out->matched_segs = best_hits;
  out->used_vad = 1;
  if (best_s >= 0.42f && (best_s - second) >= 0.07f && best_hits >= 2) {
    out->verified = 1;
    snprintf(out->reason, sizeof out->reason, "Silero VAD matched");
    return 1;
  }
  snprintf(out->reason, sizeof out->reason, "Silero VAD confidence low");
  return 0;
}

/* ---- Tier 3: Whisper short-window ASR & joint (factor, shift) / cut solver ---- */
int smart_asr_transcribe_window(const char *lang_code, const float *pcm16k, int n_samples, double window_start_s,
                                sba_seg *out_segs, int max_segs, int max_threads, volatile int *cancel_flag) {
  if (!pcm16k || n_samples <= 0 || !out_segs || max_segs <= 0) return -1;
  if (cancel_flag && *cancel_flag) return -2;
  void *a = ensure_asr();
  const sba_api *sba = smart_sba_get();
  if (!a || !sba) return -1;
  char lc[8] = "";
  canon_2(lang_code, lc);
  int n = sba->asr_transcribe(a, lc[0] ? lc : NULL, pcm16k, n_samples, out_segs, max_segs, max_threads, cancel_flag);
  if (n < 0) return n;
  for (int i = 0; i < n; i++) {
    out_segs[i].t0 += window_start_s;
    out_segs[i].t1 += window_start_s;
  }
  return n;
}

typedef struct {
  unsigned h[28];
  int n;
} TokSet;

static unsigned fnv1a(const char *s, int len) {
  unsigned h = 2166136261u;
  for (int i = 0; i < len; i++) { h ^= (unsigned char)s[i]; h *= 16777619u; }
  return h ? h : 1;
}

static void tokenize(const char *txt, TokSet *ts) {
  ts->n = 0;
  if (!txt) return;
  char w[48];
  int wl = 0, intag = 0;
  for (const char *p = txt;; p++) {
    unsigned char c = (unsigned char)*p;
    if (c == '<' || c == '{') { intag = 1; continue; }
    if (intag) { if (c == '>' || c == '}') intag = 0; if (!c) break; continue; }
    int sep = (c == 0 || c <= ' ' || (c < 128 && !isalnum(c)));
    if (!sep) {
      char lc = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : (char)c;
      if (wl < 47) w[wl++] = lc;
      continue;
    }
    if (wl >= 2 || (wl == 1 && (w[0] == 'i' || (w[0] >= '0' && w[0] <= '9')))) {
      unsigned h = fnv1a(w, wl);
      int dup = 0;
      for (int i = 0; i < ts->n; i++) if (ts->h[i] == h) { dup = 1; break; }
      if (!dup && ts->n < 28) ts->h[ts->n++] = h;
    }
    wl = 0;
    if (!c) break;
  }
}

static float tok_sim(const TokSet *a, const TokSet *b) {
  if (!a->n || !b->n) return 0.0f;
  int comm = 0;
  for (int i = 0; i < a->n; i++) {
    for (int j = 0; j < b->n; j++) if (a->h[i] == b->h[j]) { comm++; break; }
  }
  if (!comm) return 0.0f;
  int uni = a->n + b->n - comm;
  return uni > 0 ? (float)comm / (float)uni : 0.0f;
}

static float seg_cue_score(const sba_seg *asr, const TokSet *at, const Cue *cues, const TokSet *ct,
                           int ncues, double factor, double shift) {
  double a0 = asr->t0, a1 = asr->t1 > asr->t0 ? asr->t1 : asr->t0 + 0.5;
  double amid = 0.5 * (a0 + a1);
  TokSet pooled;
  pooled.n = 0;
  int any = 0;
  double best_dt = 99.0;
  for (int j = 0; j < ncues; j++) {
    double cs = cues[j].s * factor + shift;
    double ce = cues[j].e * factor + shift;
    if (ce < a0 - 1.0) continue;
    if (cs > a1 + 1.0) break;
    any = 1;
    double cmid = 0.5 * (cs + ce);
    double dt = fabs(cmid - amid);
    if (dt < best_dt) best_dt = dt;
    for (int k = 0; k < ct[j].n; k++) {
      unsigned h = ct[j].h[k];
      int dup = 0;
      for (int q = 0; q < pooled.n; q++) if (pooled.h[q] == h) { dup = 1; break; }
      if (!dup && pooled.n < 28) pooled.h[pooled.n++] = h;
    }
  }
  if (!any || !pooled.n) return 0.0f;
  int comm = 0;
  for (int i = 0; i < at->n; i++)
    for (int j = 0; j < pooled.n; j++) if (at->h[i] == pooled.h[j]) { comm++; break; }
  if (!comm) return 0.0f;
  int mn = at->n < pooled.n ? at->n : pooled.n;
  float jacc = tok_sim(at, &pooled);
  float cont = mn > 0 ? (float)comm / (float)mn : 0.0f;
  float ws = (comm >= 2 && cont > jacc) ? 0.5f * jacc + 0.5f * cont : jacc;
  if (ws < 0.14f) return 0.0f;
  float tw = (float)exp(-0.5 * (best_dt / 1.4));
  return ws * (0.55f + 0.45f * tw);
}

int smart_solve_alignment(const sba_seg *asr_segs, int n_asr, const Cue *cues, int ncues, SmartAlignResult *out) {
  if (!out) return 0;
  memset(out, 0, sizeof *out);
  out->factor = 1.0;
  if (!asr_segs || n_asr <= 0 || !cues || ncues <= 0) {
    snprintf(out->reason, sizeof out->reason, "Missing ASR segments or subtitle cues");
    return 0;
  }

  TokSet *ct = (TokSet *)calloc((size_t)ncues, sizeof *ct);
  TokSet *at = (TokSet *)calloc((size_t)n_asr, sizeof *at);
  if (!ct || !at) { free(ct); free(at); return 0; }
  for (int i = 0; i < ncues; i++) tokenize(cues[i].t, &ct[i]);
  int valid_asr = 0;
  for (int i = 0; i < n_asr; i++) {
    tokenize(asr_segs[i].text, &at[i]);
    if (at[i].n > 0) valid_asr++;
  }
  if (valid_asr == 0) {
    free(ct); free(at);
    snprintf(out->reason, sizeof out->reason, "No recognizable speech words");
    return 0;
  }

  static const double F_CANDS[7] = {
    1.0,
    25.0 / 23.976,
    23.976 / 25.0,
    24.0 / 23.976,
    23.976 / 24.0,
    25.0 / 24.0,
    24.0 / 25.0
  };

  double global_best_f = 1.0, global_best_d = 0.0;
  float global_best_score = 0.0f;
  int global_best_hits = 0;
  double global_best_resid = 0.0;
  int global_cut_flag = 0;

  double min_t = asr_segs[0].t0, max_t = asr_segs[0].t0;
  for (int i = 1; i < n_asr; i++) {
    if (asr_segs[i].t0 < min_t) min_t = asr_segs[i].t0;
    if (asr_segs[i].t0 > max_t) max_t = asr_segs[i].t0;
  }
  int multi_chk = (n_asr >= 2 && (max_t - min_t) >= 15.0);
  double split_t = 0.5 * (min_t + max_t);

  for (int fi = 0; fi < 7; fi++) {
    double f = F_CANDS[fi];
    int fi_cut_flag = 0;
    /* collect candidate shifts from strong word matches within +/-60s */
    double cands[512];
    int nc = 0;
    cands[nc++] = 0.0;
    for (int i = 0; i < n_asr && nc < 500; i++) {
      if (!at[i].n) continue;
      double amid = 0.5 * (asr_segs[i].t0 + asr_segs[i].t1);
      for (int j = 0; j < ncues && nc < 500; j++) {
        if (!ct[j].n) continue;
        double cmid = 0.5 * (cues[j].s + cues[j].e) * f;
        double d = amid - cmid;
        if (fabs(d) > 60.0) continue;
        if (tok_sim(&at[i], &ct[j]) >= 0.25f) cands[nc++] = d;
      }
    }

    double bf_d = 0.0;
    float bf_score = 0.0f;
    int bf_hits = 0;
    for (int ci = 0; ci < nc; ci++) {
      double d = cands[ci];
      float sum = 0.0f;
      int hits = 0;
      for (int i = 0; i < n_asr; i++) {
        if (!at[i].n) continue;
        float sc = seg_cue_score(&asr_segs[i], &at[i], cues, ct, ncues, f, d);
        if (sc > 0.15f) { sum += sc; hits++; }
      }
      float avg = valid_asr > 0 ? sum / valid_asr : 0.0f;
      if (avg > bf_score) { bf_score = avg; bf_d = d; bf_hits = hits; }
    }
    /* fine-tune +/-0.6s in 0.05s steps */
    double base_d = bf_d;
    for (double d = base_d - 0.6; d <= base_d + 0.601; d += 0.05) {
      float sum = 0.0f;
      int hits = 0;
      for (int i = 0; i < n_asr; i++) {
        if (!at[i].n) continue;
        float sc = seg_cue_score(&asr_segs[i], &at[i], cues, ct, ncues, f, d);
        if (sc > 0.15f) { sum += sc; hits++; }
      }
      float avg = valid_asr > 0 ? sum / valid_asr : 0.0f;
      if (avg > bf_score) { bf_score = avg; bf_d = d; bf_hits = hits; }
    }

    /* Check checkpoint consistency if audio segments span >= 15s */
    double resid = 0.0;
    if (multi_chk && bf_hits >= 2) {
      double d_early = bf_d, d_late = bf_d;
      float s_early = 0.0f, s_late = 0.0f;
      int e_cnt = 0, l_cnt = 0;
      for (int i = 0; i < n_asr; i++) {
        if (!at[i].n) continue;
        if (asr_segs[i].t0 <= split_t) e_cnt++; else l_cnt++;
      }
      if (e_cnt > 0 && l_cnt > 0) {
        for (int ci = 0; ci < nc; ci++) {
          double d = cands[ci];
          float se = 0.0f, sl = 0.0f;
          for (int i = 0; i < n_asr; i++) {
            if (!at[i].n) continue;
            float sc = seg_cue_score(&asr_segs[i], &at[i], cues, ct, ncues, f, d);
            if (asr_segs[i].t0 <= split_t) se += sc; else sl += sc;
          }
          if (se > s_early) { s_early = se; d_early = d; }
          if (sl > s_late)  { s_late  = sl; d_late  = d; }
        }
        if (s_early > 0.18f && s_late > 0.18f) {
          resid = fabs(d_early - d_late);
          /* if individual groups match strongly at DIFFERENT shifts, global score shouldn't pretend they agree */
          float comb_best = (s_early + s_late) / (float)valid_asr;
          if (resid > 1.8 && comb_best > 0.25f) fi_cut_flag = 1;
        }
      }
    }

    /* Prefer 1.0 strongly unless non-1.0 FPS genuinely scores clearly better or fixes residual */
    float adj = bf_score + (fi == 0 ? 0.03f : 0.0f) - (float)(resid > 1.8 ? 0.25 : 0.0);
    float cur_adj = global_best_score + (fabs(global_best_f - 1.0) < 1e-6 ? 0.03f : 0.0f) - (float)(global_best_resid > 1.8 ? 0.25 : 0.0);
    if (fi == 0 || adj > cur_adj) {
      global_best_f = f;
      global_best_d = bf_d;
      global_best_score = bf_score;
      global_best_hits = bf_hits;
      global_best_resid = resid;
      global_cut_flag = fi_cut_flag;
    }
  }

  free(ct);
  free(at);

  out->factor = global_best_f;
  out->shift = fabs(global_best_d) < 0.02 ? 0.0 : global_best_d;
  out->score = global_best_score;
  out->matched_segs = global_best_hits;
  out->max_residual = global_best_resid;
  out->used_asr = 1;

  if (global_best_resid > 1.8 || (global_cut_flag && global_best_score < 0.35f)) {
    out->cut_detected = 1;
    out->verified = 0;
    snprintf(out->reason, sizeof out->reason, "Scene edit/cut mismatch across checkpoints");
    return 0;
  }
  int min_hits = n_asr >= 2 ? 2 : 1;
  if (global_best_hits >= min_hits && global_best_score >= 0.28f) {
    out->verified = 1;
    snprintf(out->reason, sizeof out->reason,
             fabs(out->factor - 1.0) > 1e-4 ? "ASR synced with FPS scale" : "ASR synced");
    return 1;
  }
  snprintf(out->reason, sizeof out->reason, "ASR matches below confidence threshold");
  return 0;
}

static int timing_align_cues(const Cue *target, int nt, const Cue *ref_film, int nr, SmartAlignResult *out) {
  memset(out, 0, sizeof *out);
  out->factor = 1.0;
  if (!target || nt <= 0 || !ref_film || nr <= 0) return 0;

  sba_seg *segs = (sba_seg *)calloc((size_t)(nr > 256 ? 256 : nr), sizeof *segs);
  if (!segs) return 0;
  int ns = nr > 256 ? 256 : nr;
  double w0 = ref_film[0].s, w1 = ref_film[ns - 1].e;
  for (int i = 0; i < ns; i++) { segs[i].t0 = ref_film[i].s; segs[i].t1 = ref_film[i].e; }

  static const double F_CANDS[7] = { 1.0, 25.0/23.976, 23.976/25.0, 24.0/23.976, 23.976/24.0, 25.0/24.0, 24.0/25.0 };
  double bf = 1.0, bd = 0.0; float bs = 0.0f; int bh = 0;
  for (int fi = 0; fi < 7; fi++) {
    double f = F_CANDS[fi];
    for (double d = -45.0; d <= 45.001; d += 0.25) {
      int hits = 0;
      float s = score_time_overlap(segs, ns, w0, w1, target, nt, f, d, &hits);
      if (s + (fi == 0 ? 0.02f : 0.0f) > bs + (fabs(bf - 1.0) < 1e-6 ? 0.02f : 0.0f)) {
        bs = s; bf = f; bd = d; bh = hits;
      }
    }
  }
  for (double d = bd - 0.3; d <= bd + 0.301; d += 0.05) {
    int hits = 0;
    float s = score_time_overlap(segs, ns, w0, w1, target, nt, bf, d, &hits);
    if (s > bs) { bs = s; bd = d; bh = hits; }
  }
  free(segs);
  out->factor = bf;
  out->shift = fabs(bd) < 0.02 ? 0.0 : bd;
  out->score = bs;
  out->matched_segs = bh;
  if (bs >= 0.48f && bh >= 3) {
    out->verified = 1;
    snprintf(out->reason, sizeof out->reason, "Synced via same-language reference");
    return 1;
  }
  return 0;
}

int smart_align_safe(const char *audio_lang, const char *sub_lang,
                     const sba_seg *asr_segs, int n_asr,
                     const sba_seg *vad_segs, int n_vad, double buf_start_s, double buf_dur_s,
                     const Cue *target_cues, int n_target,
                     const Cue *ref_cues, int n_ref,
                     SmartAlignResult *out) {
  if (!out) return 0;
  memset(out, 0, sizeof *out);
  out->factor = 1.0;

  int compat = smart_lang_compatible(audio_lang, sub_lang);
  if (compat == 1 && asr_segs && n_asr > 0 && target_cues && n_target > 0) {
    if (smart_solve_alignment(asr_segs, n_asr, target_cues, n_target, out)) return 1;
    if (out->cut_detected) return 0; /* never fall through blindly after scene cut */
  }

  if (compat == 0) {
    /* Different languages (e.g. English audio + Arabic subtitle): direct ASR word matching FORBIDDEN */
    out->lang_blocked = 1;
    if (asr_segs && n_asr > 0 && ref_cues && n_ref > 0) {
      SmartAlignResult rr;
      if (smart_solve_alignment(asr_segs, n_asr, ref_cues, n_ref, &rr)) {
        Cue *shifted_ref = (Cue *)calloc((size_t)n_ref, sizeof *shifted_ref);
        if (shifted_ref) {
          for (int i = 0; i < n_ref; i++) {
            shifted_ref[i].s = ref_cues[i].s * rr.factor + rr.shift;
            shifted_ref[i].e = ref_cues[i].e * rr.factor + rr.shift;
            shifted_ref[i].t = ref_cues[i].t;
          }
          SmartAlignResult tr;
          int ok = timing_align_cues(target_cues, n_target, shifted_ref, n_ref, &tr);
          free(shifted_ref);
          if (ok) {
            *out = tr;
            out->lang_blocked = 1;
            out->used_asr = 1;
            return 1;
          }
        }
      } else if (rr.cut_detected) {
        out->cut_detected = 1;
        snprintf(out->reason, sizeof out->reason, "%s", rr.reason);
        return 0;
      }
    }
  }

  /* Tier 2 fallback: Silero VAD speech boundary alignment */
  if (vad_segs && n_vad > 0 && target_cues && n_target > 0) {
    int lang_blocked = out->lang_blocked;
    int ok = smart_vad_match_cues(vad_segs, n_vad, buf_start_s, buf_dur_s, target_cues, n_target, out);
    out->lang_blocked = lang_blocked;
    return ok;
  }

  snprintf(out->reason, sizeof out->reason, out->lang_blocked ?
           "Cross-language ASR skipped; no speech reference" : "Unable to verify alignment");
  return 0;
}

int smart_resample_s16_to_16k(const short *in_pcm, int in_frames, int in_rate, int in_ch,
                              float *out_16k, int max_out) {
  if (!in_pcm || in_frames <= 0 || in_rate <= 0 || in_ch <= 0 || !out_16k || max_out <= 0) return 0;
  double ratio = (double)in_rate / 16000.0;
  int want = (int)floor((double)in_frames / ratio);
  if (want > max_out) want = max_out;
  for (int i = 0; i < want; i++) {
    double src_pos = i * ratio;
    int idx = (int)src_pos;
    double frac = src_pos - idx;
    if (idx >= in_frames - 1) idx = in_frames - 1;
    int idx2 = (idx + 1 < in_frames) ? idx + 1 : idx;
    double s0 = 0.0, s1 = 0.0;
    for (int c = 0; c < in_ch; c++) {
      s0 += in_pcm[idx * in_ch + c];
      s1 += in_pcm[idx2 * in_ch + c];
    }
    s0 /= (in_ch * 32768.0);
    s1 /= (in_ch * 32768.0);
    out_16k[i] = (float)(s0 + (s1 - s0) * frac);
  }
  return want;
}
