#include "core/picclean.h"
#include "core/store.h"
#include "core/i18n.h"
#include "platform/plat.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SET_URI "luna://com.webos.settingsservice/setSystemSettings"
#define GET_URI "luna://com.webos.settingsservice/getSystemSettings"
#define HBC_EXEC "luna://org.webosbrew.hbchannel.service/exec"
#define SAVED_KEY "picCleanSaved"
#define MAX_WANTS 8

typedef struct {
  const char *key;
  const char *val;
  int maxVal; /* >0: clamp existing numeric value down to maxVal if higher */
} Want;

typedef struct {
  unsigned g;
  int n;
  Want w[MAX_WANTS];
} Job;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t qcv = PTHREAD_COND_INITIALIZER;
static void *(*qfn[16])(void *);
static void *qarg[16];
static int qh, qn, worker;

static int active, playing, route = -1, state = PICCLEAN_IDLE;
static unsigned gen;
static cJSON *saved, *toSave;
static int clearSaved;

const char *picclean_level(void) {
  const char *v = store_get("noiseClean", "medium");
  if (!strcmp(v, "off") || !strcmp(v, "low") || !strcmp(v, "medium") || !strcmp(v, "high")) return v;
  return "medium";
}

static int clean_str(const char *s) {
  if (!s) return 0;
  for (; *s; s++) {
    char c = *s;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr("_-.:,{}[]\" ", c)))
      return 0;
  }
  return 1;
}

static int ok_of(const cJSON *o) {
  return o && cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "returnValue"));
}

static cJSON *direct_call(const char *uri, const char *payload) {
  char *r = plat_luna_call(uri, payload, 3000);
  if (!r) return NULL;
  cJSON *j = cJSON_Parse(r);
  free(r);
  return j;
}

static cJSON *via_hbc(const char *uri, const char *payload) {
  if (!clean_str(payload)) return NULL;
  char cmd[1600];
  snprintf(cmd, sizeof cmd, "luna-send -n 1 -f %s '%s'", uri, payload);
  cJSON *p = cJSON_CreateObject();
  if (!p) return NULL;
  cJSON_AddStringToObject(p, "command", cmd);
  char *ps = cJSON_PrintUnformatted(p);
  cJSON_Delete(p);
  char *r = ps ? plat_luna_call(HBC_EXEC, ps, 4000) : NULL;
  free(ps);
  if (!r) return NULL;
  cJSON *j = cJSON_Parse(r);
  free(r);
  if (!j) return NULL;
  const cJSON *rv = cJSON_GetObjectItemCaseSensitive(j, "returnValue");
  const cJSON *out = cJSON_GetObjectItemCaseSensitive(j, "stdoutString");
  cJSON *res = (cJSON_IsTrue(rv) && cJSON_IsString(out)) ? cJSON_Parse(out->valuestring) : NULL;
  cJSON_Delete(j);
  return res;
}

static cJSON *luna_call(const char *uri, const char *payload) {
  int r;
  pthread_mutex_lock(&mu);
  r = route;
  pthread_mutex_unlock(&mu);
  if (r == 0) return direct_call(uri, payload);
  if (r == 1) return via_hbc(uri, payload);
  if (r == 2) return NULL;

  cJSON *o = direct_call(uri, payload);
  int found;
  if (ok_of(o)) {
    found = 0;
  } else {
    cJSON_Delete(o);
    o = via_hbc(uri, payload);
    found = ok_of(o) ? 1 : 2;
    if (found == 2) { cJSON_Delete(o); o = NULL; }
  }
  pthread_mutex_lock(&mu);
  route = found;
  if (found == 2) state = PICCLEAN_BLOCKED;
  pthread_mutex_unlock(&mu);
  fprintf(stderr, "[picclean] TV picture service: %s\n",
    found == 0 ? "direct luna access" : found == 1 ? "via Homebrew Channel" : "blocked on this TV (no root)");
  return o;
}

static int set_one(const char *k, const char *v) {
  char pl[512];
  snprintf(pl, sizeof pl, "{\"category\":\"picture\",\"settings\":{\"%s\":\"%s\"}}", k, v);
  cJSON *o = luna_call(SET_URI, pl);
  int ok = ok_of(o);
  cJSON_Delete(o);
  return ok;
}

static int set_keys(const cJSON *settings, cJSON *appliedOut) {
  if (!settings || !cJSON_GetArraySize(settings)) return 1;
  int plain = 1;
  const cJSON *x;
  cJSON_ArrayForEach(x, settings) {
    if (cJSON_IsString(x) && strchr(x->valuestring, '|')) { plain = 0; break; }
  }
  if (plain) {
    char *js = cJSON_PrintUnformatted(settings);
    if (js) {
      char pl[1200];
      snprintf(pl, sizeof pl, "{\"category\":\"picture\",\"settings\":%s}", js);
      free(js);
      cJSON *o = luna_call(SET_URI, pl);
      int ok = ok_of(o);
      cJSON_Delete(o);
      if (ok) {
        cJSON_ArrayForEach(x, settings) {
          if (appliedOut && x->string && cJSON_IsString(x))
            cJSON_AddStringToObject(appliedOut, x->string, x->valuestring);
        }
        return 1;
      }
    }
  }
  int any = 0;
  cJSON_ArrayForEach(x, settings) {
    if (!x->string || !cJSON_IsString(x)) continue;
    char ch[160];
    snprintf(ch, sizeof ch, "%s", x->valuestring);
    int took = 0;
    for (char *c = strtok(ch, "|"); c && !took; c = strtok(NULL, "|")) {
      if (set_one(x->string, c)) {
        took = 1;
        any = 1;
        if (appliedOut) cJSON_AddStringToObject(appliedOut, x->string, c);
      }
    }
    if (!took) fprintf(stderr, "[picclean] picture.%s rejected by this TV\n", x->string);
  }
  return any;
}

static cJSON *get_picture_keys(const Job *j) {
  char pl[640];
  int n = snprintf(pl, sizeof pl, "{\"category\":\"picture\",\"keys\":[");
  for (int i = 0; i < j->n && n < (int)sizeof pl - 48; i++) {
    n += snprintf(pl + n, sizeof pl - (size_t)n, "%s\"%s\"", i ? "," : "", j->w[i].key);
  }
  snprintf(pl + n, sizeof pl - (size_t)n, "]}");
  return luna_call(GET_URI, pl);
}

static int restore_picture(const cJSON *s) {
  if (!s || !cJSON_GetArraySize(s)) return 1;
  return set_keys(s, NULL);
}

static void *stop_job(void *ud) {
  cJSON *s = ud;
  int ok = restore_picture(s);
  fprintf(stderr, "[picclean] original picture settings %s\n", ok ? "restored" : "restore failed (will retry)");
  if (ok) {
    pthread_mutex_lock(&mu);
    clearSaved = 1;
    if (state == PICCLEAN_APPLIED) state = PICCLEAN_IDLE;
    pthread_mutex_unlock(&mu);
  }
  cJSON_Delete(s);
  return NULL;
}

static void *start_job(void *ud) {
  Job *j = ud;
  cJSON *o = get_picture_keys(j);
  const cJSON *have = o ? cJSON_GetObjectItemCaseSensitive(o, "settings") : NULL;
  if (!cJSON_IsObject(have)) {
    cJSON_Delete(o);
    free(j);
    pthread_mutex_lock(&mu);
    if (route == 2) state = PICCLEAN_BLOCKED;
    else if (state != PICCLEAN_BLOCKED) state = PICCLEAN_UNSUPPORTED;
    pthread_mutex_unlock(&mu);
    return NULL;
  }

  cJSON *nw = cJSON_CreateObject();
  cJSON *was = cJSON_CreateObject();
  for (int i = 0; i < j->n; i++) {
    const Want *w = &j->w[i];
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(have, w->key);
    if (!cJSON_IsString(v) || !clean_str(v->valuestring) || cJSON_GetObjectItemCaseSensitive(nw, w->key)) continue;
    char target[160] = "";
    if (w->maxVal > 0) {
      char *end = NULL;
      long cur = strtol(v->valuestring, &end, 10);
      if (end == v->valuestring || *end || cur <= w->maxVal) continue;
      long next = cur > 20 ? w->maxVal : cur - 4;
      if (next < 10) next = 10;
      if (next >= cur) continue;
      snprintf(target, sizeof target, "%ld", next);
    } else {
      char first[64];
      snprintf(first, sizeof first, "%.*s", (int)strcspn(w->val, "|"), w->val);
      if (!strcmp(v->valuestring, first)) continue;
      snprintf(target, sizeof target, "%s", w->val);
    }
    cJSON_AddStringToObject(nw, w->key, target);
    cJSON_AddStringToObject(was, w->key, v->valuestring);
  }

  cJSON *applied = cJSON_CreateObject();
  int changed = 0;
  cJSON *keep = cJSON_CreateObject();
  if (nw && was && applied && keep) {
    set_keys(nw, applied);
    const cJSON *x;
    cJSON_ArrayForEach(x, applied) {
      const cJSON *prev = cJSON_GetObjectItemCaseSensitive(was, x->string);
      if (cJSON_IsString(prev)) {
        cJSON_AddStringToObject(keep, x->string, prev->valuestring);
        changed++;
      }
    }
  }
  cJSON_Delete(applied);
  cJSON_Delete(nw);
  cJSON_Delete(was);
  cJSON_Delete(o);

  pthread_mutex_lock(&mu);
  int stale = j->g != gen;
  if (!stale) {
    if (cJSON_GetArraySize(keep)) {
      cJSON_Delete(saved);
      saved = keep;
      keep = NULL;
      cJSON_Delete(toSave);
      toSave = cJSON_Duplicate(saved, 1);
      active = 1;
    }
    state = PICCLEAN_APPLIED;
  }
  pthread_mutex_unlock(&mu);

  if (stale && keep && cJSON_GetArraySize(keep)) restore_picture(keep);
  fprintf(stderr, "[picclean] applied level=%s (%d setting(s) adjusted)\n", picclean_level(), changed);
  cJSON_Delete(keep);
  free(j);
  return NULL;
}

static void *worker_run(void *ud) {
  (void)ud;
  plat_thread_background(8);
  for (;;) {
    pthread_mutex_lock(&mu);
    while (!qn) pthread_cond_wait(&qcv, &mu);
    void *(*fn)(void *) = qfn[qh];
    void *a = qarg[qh];
    qh = (qh + 1) % 16;
    qn--;
    pthread_mutex_unlock(&mu);
    fn(a);
  }
  return NULL;
}

static void enqueue(void *(*fn)(void *), void *arg) {
  pthread_mutex_lock(&mu);
  if (!worker) {
    pthread_t t;
    if (!pthread_create(&t, NULL, worker_run, NULL)) {
      pthread_detach(t);
      worker = 1;
    }
  }
  if (worker && qn < 16) {
    int i = (qh + qn) % 16;
    qfn[i] = fn;
    qarg[i] = arg;
    qn++;
    pthread_cond_signal(&qcv);
    pthread_mutex_unlock(&mu);
    return;
  }
  pthread_mutex_unlock(&mu);
  if (fn == stop_job) cJSON_Delete(arg);
  else free(arg);
}

static void add_want(Job *j, const char *key, const char *val, int maxVal) {
  if (j->n < MAX_WANTS) j->w[j->n++] = (Want){ key, val, maxVal };
}

static void build_job(Job *j, const char *lv) {
  if (!strcmp(lv, "low")) {
    add_want(j, "noiseReduction", "low|auto", 0);
    add_want(j, "mpegNoiseReduction", "low|auto", 0);
    add_want(j, "smoothGradation", "low", 0);
    add_want(j, "edgeEnhancer", "off", 0);
  } else if (!strcmp(lv, "medium")) {
    add_want(j, "noiseReduction", "medium|low|on", 0);
    add_want(j, "mpegNoiseReduction", "medium|low|on", 0);
    add_want(j, "smoothGradation", "medium|low", 0);
    add_want(j, "edgeEnhancer", "off", 0);
    add_want(j, "superResolution", "off", 0);
  } else if (!strcmp(lv, "high")) {
    add_want(j, "noiseReduction", "high|medium|on", 0);
    add_want(j, "mpegNoiseReduction", "high|medium|on", 0);
    add_want(j, "smoothGradation", "high|medium", 0);
    add_want(j, "edgeEnhancer", "off", 0);
    add_want(j, "superResolution", "off", 0);
    add_want(j, "sharpness", "", 12);
  }
}

void picclean_start(void) {
  pthread_mutex_lock(&mu);
  playing = 1;
  if (route == 2) { state = PICCLEAN_BLOCKED; pthread_mutex_unlock(&mu); return; }
  const char *lv = picclean_level();
  if (!strcmp(lv, "off")) { pthread_mutex_unlock(&mu); return; }
  int go = !active;
  unsigned g = go ? ++gen : gen;
  pthread_mutex_unlock(&mu);
  if (!go) return;

  Job *j = calloc(1, sizeof *j);
  if (!j) return;
  j->g = g;
  build_job(j, lv);
  if (!j->n) { free(j); return; }
  enqueue(start_job, j);
}

void picclean_stop(void) {
  pthread_mutex_lock(&mu);
  playing = 0;
  gen++;
  cJSON *s = active ? saved : NULL;
  if (active) { saved = NULL; active = 0; }
  pthread_mutex_unlock(&mu);
  if (s) enqueue(stop_job, s);
}

void picclean_refresh(void) {
  pthread_mutex_lock(&mu);
  int wasPlaying = playing;
  pthread_mutex_unlock(&mu);
  picclean_stop();
  if (wasPlaying) picclean_start();
}

void picclean_tick(void) {
  static int first = 1;
  if (first) {
    first = 0;
    cJSON *s = store_node(SAVED_KEY);
    if (cJSON_IsObject(s) && cJSON_GetArraySize(s)) {
      fprintf(stderr, "[picclean] restoring picture settings left from previous session\n");
      cJSON *dup = cJSON_Duplicate(s, 1);
      if (dup) enqueue(stop_job, dup);
    }
  }
  pthread_mutex_lock(&mu);
  cJSON *s = toSave;
  toSave = NULL;
  int clr = clearSaved;
  clearSaved = 0;
  pthread_mutex_unlock(&mu);
  if (s) {
    store_set_node(SAVED_KEY, s);
    store_flush();
  } else if (clr && !active) {
    store_remove(SAVED_KEY);
    store_flush();
  }
}

void picclean_quit(void) {
  pthread_mutex_lock(&mu);
  cJSON *s = active ? saved : NULL;
  if (active) { saved = NULL; active = 0; }
  gen++;
  pthread_mutex_unlock(&mu);
  if (s) {
    if (restore_picture(s)) store_remove(SAVED_KEY);
    cJSON_Delete(s);
  }
}

int picclean_state(void) {
  pthread_mutex_lock(&mu);
  int s = state;
  pthread_mutex_unlock(&mu);
  return s;
}

const char *picclean_status_text(void) {
  if (!strcmp(picclean_level(), "off")) return T("Off: TV picture settings unchanged");
  int st = picclean_state();
  if (st == PICCLEAN_BLOCKED) return T("Clean source filter active; TV picture controls require root");
  if (st == PICCLEAN_APPLIED) return T("TV noise, grain & speckle reduction active during playback");
  return T("Reduces grain, speckles & compression noise while choosing cleaner 4K sources");
}
