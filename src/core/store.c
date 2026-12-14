#include "platform/plat.h"
#include "core/store.h"
#include "core/storage_budget.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <fcntl.h>
#include <dirent.h>
#include <SDL2/SDL.h>

static char dir[1024], path[1100];
/* two trees: the root (state.json: the device, the account, and the main profile, under today's keys) and, while an
   extra profile is in use, that person's own file. A person's keys (preferences, library, their own lists) read and
   write the person's tree then; every other key, and every key while main is in use, the root. With one profile
   there is only the root: nothing changes (no new key, no new file) */
typedef struct { cJSON *j; char path[1200]; cJSON **ix; unsigned cap; int stale, dirty; Uint32 dirtyAt; } Tree;
static Tree R = { .stale = 1 }, P = { .stale = 1 };
static cJSON *root; /* (R.j: kept by this name for the code below) */

static char *read_all(const char *p, size_t *len) {
  FILE *f = fopen(p, "rb"); if (!f) return NULL;
  if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
  long n = ftell(f);
  if (n < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return NULL; }
  char *b = malloc((size_t)n + 1); if (!b) { fclose(f); return NULL; }
  size_t got = n ? fread(b, 1, (size_t)n, f) : 0; fclose(f); b[got] = 0; if (len) *len = got; return b;
}
static int is_cache_path(const char *p);
static int write_all(const char *p, const void *data, size_t len) {
  int cat = is_cache_path(p) ? SB_BUD_CACHE : SB_BUD_DATA;
  long long oldSz = 0; struct stat st;
  if (!stat(p, &st) && S_ISREG(st.st_mode)) oldSz = (long long)st.st_size;
  if (!budget_reserve(cat, (long long)len, p)) {
    if (cat == SB_BUD_CACHE) return 0; /* non-critical cache write cleanly skipped under hard cap */
  }
  static unsigned seq; char tmp[1240]; snprintf(tmp, sizeof tmp, "%s.%u.tmp", p, __sync_add_and_fetch(&seq, 1)); /* the writer thread and the exit flush never share one */
  FILE *f = fopen(tmp, "wb"); if (!f) { budget_release(cat, (long long)len, 0); return 0; }
  size_t w = fwrite(data, 1, len, f); int fc = fclose(f);
  if (w != len || fc != 0) { remove(tmp); budget_release(cat, (long long)len, 0); return 0; }
  int ok = rename(tmp, p) == 0;
  if (!ok) remove(tmp);
  budget_release(cat, (long long)len, ok ? (long long)len - oldSz : 0);
  return ok;
}
void store_init(const char *dataDir) {
  snprintf(dir, sizeof dir, "%s", dataDir); snprintf(path, sizeof path, "%s/state.json", dir); snprintf(R.path, sizeof R.path, "%s", path);
  char *t = read_all(path, NULL); root = t ? cJSON_Parse(t) : NULL; free(t);
  if (!root) root = cJSON_CreateObject();
  R.j = root; R.stale = 1;
  char c[1100]; snprintf(c, sizeof c, "%s/cache", dir); mkdir(c, 0755);
}
const char *store_data_dir(void) { return dir; }
/* a person's keys (see core/profiles.h): read and written in the person's own tree while an extra profile is in use */
static const char *const PERSON[] = { "seekStep", "bingeWatch", "enableNextVideo", "nextCard", "showChapters", "seekPreviews", "seekPreviewsWait", "sourceStart", "sourceFilter", "skipIntro",
  "aspectMode", "bgTrailer", "bgTrailerVol", "trailerPlace", "subsLang", "subsMode", "subtitleSize", "subsFont", "subsFontAr", "subsColor", "subsOutlineColor", "subsBgStyle",
  "subsBright", "subsPosPct", "subsPosition", "subsAssStyle", "defaultAudioTrack", "enableDefaultAudioTrack", "uiSound", "accent", "clockFormat", "spoilers",
  "ssDelay", "uiLang", "libSort", "homeLayout", "homeScale", "homeStyle", "traktScrobble", "traktMarks", "traktCw", "traktRows",
  "lib", "streams", "notifs", "cwHide", "upHide", "twHide", "twPbDrop", "livePins", "liveRecent", "showPrefs", "wlDay", "prevReadySeen",
  "tasteMarks", "tasteStarts", "tasteQuiet", "tasteLast", "tasteRest", "tasteFall", "tasteCalls", "tasteListed", "tasteMoods", "tasteOffered", NULL }; /* (Taste: core/taste.h) */
const char *store_person_key_at(int i) { return i >= 0 && i < (int)(sizeof PERSON / sizeof *PERSON) ? PERSON[i] : NULL; }
int store_is_person_key(const char *k) { if (!k) return 0; if (!strncmp(k, "aspect_", 7) || !strncmp(k, "adOn_", 5)) return 1; /* (a film's picture size; an addon on or off: a person's, each key its own) */ for (int i = 0; PERSON[i]; i++) if (!strcmp(PERSON[i], k)) return 1; return 0; }
int store_is_person_pref(const char *k) { if (!store_is_person_key(k) || !strncmp(k, "aspect_", 7) || !strncmp(k, "adOn_", 5)) return 0; for (int i = 0; PERSON[i]; i++) { if (!strcmp(PERSON[i], "lib")) return 0; if (!strcmp(PERSON[i], k)) return 1; } return 0; }
static Tree *tree_of(const char *k) { return P.j && store_is_person_key(k) ? &P : &R; }
cJSON *store_tree(int root) { return root || !P.j ? R.j : P.j; }
/* settings are read while drawing (every frame, in places): a hash index over a tree, rebuilt after any change of
   its keys (the root is a list walked with strcmp, and the library and progress entries make it long) */
static unsigned hstr(const char *s) { unsigned h = 2166136261u; while (*s) h = (h ^ (unsigned char)*s++) * 16777619u; return h; }
static cJSON *tfind(Tree *t, const char *k) {
  if (!t->j || !k) return NULL;
  if (t->stale) { t->stale = 0; unsigned n = (unsigned)cJSON_GetArraySize(t->j), cap = 64; while (cap < n * 2) cap <<= 1;
    if (cap != t->cap) { free(t->ix); t->ix = malloc(cap * sizeof *t->ix); t->cap = cap; } memset(t->ix, 0, t->cap * sizeof *t->ix);
    cJSON *it; cJSON_ArrayForEach(it, t->j) if (it->string) { unsigned i = hstr(it->string) & (t->cap - 1); while (t->ix[i] && strcmp(t->ix[i]->string, it->string)) i = (i + 1) & (t->cap - 1); if (!t->ix[i]) t->ix[i] = it; } }
  unsigned i = hstr(k) & (t->cap - 1); cJSON *v;
  while ((v = t->ix[i]) && strcmp(v->string, k)) i = (i + 1) & (t->cap - 1);
  return v;
}
static cJSON *find(const char *k) { return tfind(tree_of(k), k); }
static unsigned serial = 1;
unsigned store_serial(void) { return serial; }
static void (*personSetHook)(const char *k);
void store_on_person_set(void (*f)(const char *k)) { personSetHook = f; }
static void ttouch(Tree *t) { t->dirty = 1; t->dirtyAt = SDL_GetTicks(); t->stale = 1; serial++; }
static void touch_key(const char *k) { ttouch(tree_of(k)); if (personSetHook && store_is_person_key(k)) personSetHook(k); }
/* the Appearance studio's previews (screens/board.c): a value read in place of the kept one while it is shown, never saved nor synced */
static struct { char k[32], v[64]; } prevKV[8]; static int nPrev;
const char *store_kept(const char *k, const char *def) { cJSON *v = find(k); return cJSON_IsString(v) && v->valuestring ? v->valuestring : def; }
const char *store_get(const char *k, const char *def) { for (int i = 0; i < nPrev; i++) if (!strcmp(prevKV[i].k, k)) return prevKV[i].v; return store_kept(k, def); }
void store_preview(const char *k, const char *v) { int i = 0; while (i < nPrev && strcmp(prevKV[i].k, k)) i++;
  if (!v) { if (i < nPrev) { prevKV[i] = prevKV[--nPrev]; serial++; } return; }
  if (i == nPrev) { if (nPrev >= 8) return; nPrev++; snprintf(prevKV[i].k, sizeof prevKV[i].k, "%s", k); } else if (!strcmp(prevKV[i].v, v)) return;
  snprintf(prevKV[i].v, sizeof prevKV[i].v, "%s", v); serial++; }
void store_preview_clear(void) { if (nPrev) { nPrev = 0; serial++; } }
void store_set(const char *k, const char *val) {
  const char *cur = store_kept(k, NULL); if (cur && val && !strcmp(cur, val)) return; if (!cur && !val) return;
  cJSON *t = tree_of(k)->j; cJSON_DeleteItemFromObjectCaseSensitive(t, k); if (val) cJSON_AddStringToObject(t, k, val); touch_key(k); }
cJSON *store_node(const char *k) { return find(k); }
void store_set_node(const char *k, cJSON *n) { if (n && find(k) == n) { touch_key(k); return; } /* the store's own node, changed in place */ cJSON *t = tree_of(k)->j; cJSON_DeleteItemFromObjectCaseSensitive(t, k); if (n) cJSON_AddItemToObject(t, k, n); touch_key(k); }
void store_remove(const char *k) { if (find(k)) { cJSON_DeleteItemFromObjectCaseSensitive(tree_of(k)->j, k); touch_key(k); } }
/* the root's own keys, whoever is in use: what is the account's (the real Stremio library, pulled and pushed), never a person's file */
cJSON *store_root_node(const char *k) { return tfind(&R, k); }
const char *store_root_get(const char *k, const char *def) { cJSON *v = tfind(&R, k); return cJSON_IsString(v) && v->valuestring ? v->valuestring : def; }
void store_root_set(const char *k, const char *val) { const char *cur = store_root_get(k, NULL); if ((cur && val && !strcmp(cur, val)) || (!cur && !val)) return; cJSON_DeleteItemFromObjectCaseSensitive(root, k); if (val) cJSON_AddStringToObject(root, k, val); ttouch(&R); }
void store_root_set_node(const char *k, cJSON *n) { if (n && tfind(&R, k) == n) { ttouch(&R); return; } cJSON_DeleteItemFromObjectCaseSensitive(root, k); if (n) cJSON_AddItemToObject(root, k, n); ttouch(&R); }
void store_root_remove(const char *k) { if (tfind(&R, k)) { cJSON_DeleteItemFromObjectCaseSensitive(root, k); ttouch(&R); } }
/* cache files are written on a thread of their own: a disk write in the middle of a frame was a long frame on the TV
   (its flash can take tens of ms) */
#include <pthread.h>
typedef struct CW { char path[1200]; unsigned char *data; size_t len; struct CW *next; } CW;
static CW *cwHead, *cwTail; static pthread_mutex_t cwMu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cwCv = PTHREAD_COND_INITIALIZER; static int cwThread; static int cwBusy; static pthread_cond_t cwDone = PTHREAD_COND_INITIALIZER;
static void cache_prune_soon(int failed);
static int is_cache_path(const char *p);
static void *cw_run(void *a) { plat_thread_background(15); (void)a;
  for (;;) { pthread_mutex_lock(&cwMu); cwBusy = 0; pthread_cond_broadcast(&cwDone); while (!cwHead) pthread_cond_wait(&cwCv, &cwMu); CW *w = cwHead; cwHead = w->next; if (!cwHead) cwTail = NULL; cwBusy = 1; pthread_mutex_unlock(&cwMu);
    if (!w->data) { remove(w->path); free(w); continue; } /* (a removal, in its turn after the writes before it) */
    int ok = write_all(w->path, w->data, w->len), cache = is_cache_path(w->path); size_t n = w->len; free(w->data); free(w);
    if (cache) { static long written; written += (long)n; if (!ok) { fprintf(stderr, "[cache] a write failed (the disk full?): pruning now\n"); cache_prune_soon(1); written = 0; } else if (written > cache_cap_bytes() / 8 && cache_cap_bytes() > 0) { cache_prune_soon(0); written = 0; } } } /* (kept under its cap while running, not only at start) */
  return NULL; }
static void write_later(const char *path, unsigned char *own, size_t len) { /* own: malloc'd, taken */
  CW *w = malloc(sizeof *w); if (!w) { free(own); return; }
  snprintf(w->path, sizeof w->path, "%s", path); w->data = own; w->len = len; w->next = NULL;
  pthread_mutex_lock(&cwMu);
  if (!cwThread) { pthread_t t; if (pthread_create(&t, NULL, cw_run, NULL) == 0) { pthread_detach(t); cwThread = 1; } }
  if (!cwThread) { pthread_mutex_unlock(&cwMu); write_all(w->path, w->data, w->len); free(w->data); free(w); return; }
  if (cwTail) cwTail->next = w; else cwHead = w; cwTail = w; pthread_cond_signal(&cwCv); pthread_mutex_unlock(&cwMu);
}
/* every write already queued done (a person's file read straight after it was let go reads what was written) */
void store_writes_wait(void) { pthread_mutex_lock(&cwMu); while (cwThread && (cwHead || cwBusy)) pthread_cond_wait(&cwDone, &cwMu); pthread_mutex_unlock(&cwMu); }
/* a file of the data folder removed after every write already on its way to it (a deleted profile's file is never
   written back by a write queued before the delete) */
void store_remove_file(const char *path) { remove(path);
  CW *w = malloc(sizeof *w); if (!w) return; snprintf(w->path, sizeof w->path, "%s", path); w->data = NULL; w->len = 0; w->next = NULL;
  pthread_mutex_lock(&cwMu); if (!cwThread) { pthread_mutex_unlock(&cwMu); free(w); return; }
  if (cwTail) cwTail->next = w; else cwHead = w; cwTail = w; pthread_cond_signal(&cwCv); pthread_mutex_unlock(&cwMu); }
static void cache_path(const char *key, char *out, size_t cap);
void cache_write(const char *key, const unsigned char *data, size_t len) { char p[1200]; cache_path(key, p, sizeof p); unsigned char *c = malloc(len ? len : 1); if (!c) return; if (data && len) memcpy(c, data, len); write_later(p, c, len); }
static void tree_flush(Tree *t) { if (!t->j || !t->dirty) return; t->dirty = 0; char *x = cJSON_PrintUnformatted(t->j); if (!x) return; if (!write_all(t->path, x, strlen(x))) fprintf(stderr, "[store] could not write a state file\n"); free(x); }
void store_flush(void) { tree_flush(&R); tree_flush(&P); }
/* while running, the state is printed here and written by the writer thread (the file is a few hundred KB with a
   library); store_flush() at exit writes it at once */
static void tree_pump(Tree *t) { if (!t->j || !t->dirty || SDL_GetTicks() - t->dirtyAt <= 1500) return; t->dirty = 0; char *x = cJSON_PrintUnformatted(t->j); if (x) write_later(t->path, (unsigned char *)x, strlen(x)); }
void store_pump(void) { tree_pump(&R); tree_pump(&P); }
/* the person in use: an extra profile's tree (parsed elsewhere, off the drawing thread) and its file, taken; NULL: main
   (the root alone). The tree before is written out first */
void store_person_attach(cJSON *tree, const char *file) {
  if (P.j) { if (P.dirty) { char *x = cJSON_PrintUnformatted(P.j); if (x) write_later(P.path, (unsigned char *)x, strlen(x)); } cJSON_Delete(P.j); } /* (written by the writer thread: never a long frame) */
  P.j = tree; P.stale = 1; P.dirty = 0; snprintf(P.path, sizeof P.path, "%s", tree && file ? file : ""); serial++; }
int store_person_on(void) { return P.j != NULL; }
/* a JSON file of the data folder read whole (a person's file, a parked list): NULL when absent; a file that fails to
   parse is kept aside as <file>.bad and *bad set (never another person's data in its place) */
cJSON *store_read_json(const char *file, int *bad) { if (bad) *bad = 0; char *t = read_all(file, NULL); if (!t) return NULL; cJSON *j = cJSON_Parse(t); free(t);
  if (!j) { char b[1300]; snprintf(b, sizeof b, "%s.bad", file); rename(file, b); if (bad) *bad = 1; fprintf(stderr, "[store] a state file did not read: kept aside\n"); } return j; }
int store_write_json(const char *file, const cJSON *j) { char *x = cJSON_PrintUnformatted(j); if (!x) return 0; int ok = write_all(file, x, strlen(x)); free(x); return ok; }
long long store_free_bytes(void) { struct statvfs v; if (statvfs(dir, &v)) return -1; return (long long)v.f_bavail * (long long)v.f_frsize; }

/* ---- file cache ---------------------------------------------------------------------------- */
static void cache_path(const char *key, char *out, size_t cap) {
  unsigned long long h1 = 1469598103934665603ULL; unsigned h2 = 2166136261u; for (const unsigned char *p = (const unsigned char *)key; *p; p++) { h1 = (h1 ^ *p) * 1099511628211ULL; h2 = (h2 ^ *p) * 16777619u; }
  snprintf(out, cap, "%s/cache/%016llx%08x", dir, h1, h2);
}
unsigned char *cache_read(const char *key, long maxAge, size_t *len) {
  char p[1200]; cache_path(key, p, sizeof p);
  struct stat st; if (stat(p, &st)) return NULL;
  if (maxAge > 0 && time(NULL) - st.st_mtime > maxAge) return NULL;
  unsigned char *b = (unsigned char *)read_all(p, len);
  if (b) { struct timespec ts[2] = { { 0, UTIME_NOW }, { 0, UTIME_OMIT } }; utimensat(AT_FDCWD, p, ts, 0); } /* last used: the access time (the change time says how fresh it is) */
  return b;
}
/* pictures on screen (and the ones just drawn): never pruned. The picture cache hands the names over now and then */
static pthread_mutex_t protMu = PTHREAD_MUTEX_INITIALIZER; static char (*prot)[40]; static int nprot;
void cache_basename(const char *key, char *out, size_t cap) { char p[1200]; cache_path(key, p, sizeof p); const char *b = strrchr(p, '/'); snprintf(out, cap, "%s", b ? b + 1 : p); }
void cache_protect_set(const char (*names)[40], int n) { pthread_mutex_lock(&protMu); free(prot); prot = n > 0 ? malloc(sizeof *prot * (size_t)n) : NULL; nprot = prot ? n : 0; if (prot) memcpy(prot, names, sizeof *prot * (size_t)n); pthread_mutex_unlock(&protMu); }
static int is_protected(const char *name) { int r = 0; pthread_mutex_lock(&protMu); for (int i = 0; i < nprot && !r; i++) r = !strcmp(prot[i], name); pthread_mutex_unlock(&protMu); return r; }
/* the cache folder is kept under a cap, the least recently used files going first (the TV's app partition has
   little room: a full one breaks installs). Run once at start, on a thread of its own */
typedef struct { char name[40]; time_t at; long size; } CEnt;
static int cent_cmp(const void *a, const void *b) { time_t x = ((const CEnt *)a)->at, y = ((const CEnt *)b)->at; return x < y ? -1 : x > y; }
static long capBytes, askBytes, keptBytes = -1;
long cache_cap_bytes(void) { return capBytes; }
long cache_kept_bytes(void) { return __atomic_load_n(&keptBytes, __ATOMIC_RELAXED); }
static void *prune_run(void *a) { (void)a; plat_thread_background(15);
  char d[1100]; snprintf(d, sizeof d, "%s/cache", dir); DIR *dd = opendir(d); if (!dd) return NULL;
  int n = 0, cap = 4096; CEnt *e = malloc((size_t)cap * sizeof *e); long total = 0; struct dirent *de;
  if (!e) { closedir(dd); return NULL; }
  while ((de = readdir(dd))) { if (de->d_name[0] == '.' || strlen(de->d_name) >= sizeof e[0].name) continue; char p[1200]; snprintf(p, sizeof p, "%s/%s", d, de->d_name); struct stat st; if (stat(p, &st) || !S_ISREG(st.st_mode)) continue;
    if (n == cap) { int nc = cap * 2; CEnt *ne = realloc(e, (size_t)nc * sizeof *e); if (!ne) break; e = ne; cap = nc; }
    snprintf(e[n].name, sizeof e[n].name, "%s", de->d_name); e[n].at = st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime; e[n].size = st.st_size; total += st.st_size; n++; }
  closedir(dd);
  { /* Dynamic budget-aware cache cap: bounded both by askBytes, 15% of free, and unified 500 MB ceiling */
    struct statvfs v; long long fr = -1; if (!statvfs(d, &v)) fr = (long long)v.f_bavail * (long long)v.f_frsize;
    long long budAvail = budget_available_for(SB_BUD_CACHE, 1) + total;
    if (fr >= 0) { long long c = (fr + total) * 15 / 100; if (c < 32LL << 20) c = 32LL << 20; if (askBytes > 0 && c > askBytes) c = askBytes; if (fr < 16LL << 20) { long long sh = total - ((16LL << 20) - fr); c = sh < (8LL << 20) ? (8LL << 20) : sh < c ? sh : c; }
      if (budAvail < c) c = budAvail;
      capBytes = (long)c; } else if (budAvail < capBytes) capBytes = (long)budAvail; }
  if (total > capBytes) { qsort(e, n, sizeof *e, cent_cmp); long goal = capBytes * 3 / 4; int del = 0, kept = 0;
    for (int i = 0; i < n && total > goal; i++) { if (is_protected(e[i].name)) { kept++; continue; } /* (on screen: kept) */ char p[1200]; snprintf(p, sizeof p, "%s/%s", d, e[i].name); if (!remove(p)) { total -= e[i].size; del++; } }
    if (kept) fprintf(stderr, "[cache] %d pictures on screen kept\n", kept);
    fprintf(stderr, "[cache] %d files removed, %ld KB kept\n", del, total / 1024); }
  __atomic_store_n(&keptBytes, total, __ATOMIC_RELAXED);
  free(e); return NULL;
}
/* the cap: what was asked, and never more than a quarter of the space left (a nearly full TV keeps a small cache, never fills the disk) */
void cache_prune_start(int capMb) { askBytes = capBytes = (long)capMb * 1024 * 1024; /* (the real cap: worked out at each prune, prune_run) */
  budget_set_prot_cb(is_protected);
  { struct statvfs v; char d[1100]; snprintf(d, sizeof d, "%s", dir); if (!statvfs(d, &v)) { long long fr = (long long)v.f_bavail * (long long)v.f_frsize, q = fr * 15 / 100; if (q < 32LL << 20) q = 32LL << 20; if (q < capBytes) capBytes = (long)q; fprintf(stderr, "[cache] %lld MB free: the cache kept under %ld MB\n", fr >> 20, capBytes >> 20); } }
  pthread_t t; if (!pthread_create(&t, NULL, prune_run, NULL)) pthread_detach(t); }
static int is_cache_path(const char *p) { return strstr(p, "/cache/") != NULL; }
static void cache_prune_soon(int failed) { (void)failed; static Uint32 lastAt; Uint32 now = SDL_GetTicks(); if (!failed && lastAt && now - lastAt < 20000) return; lastAt = now; pthread_t t; if (capBytes > 0 && !pthread_create(&t, NULL, prune_run, NULL)) pthread_detach(t); }
int cache_file(const char *key, long maxAge, char *p, size_t cap) {
  cache_path(key, p, cap); struct stat st; if (stat(p, &st)) return 0;
  return !(maxAge > 0 && time(NULL) - st.st_mtime > maxAge);
}

