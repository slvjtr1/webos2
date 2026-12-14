#include "core/storage_budget.h"
#include "cJSON.h"
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/statvfs.h>
#endif

typedef struct {
  char path[1400];
  time_t mtime;
  long long size;
  int cat;
} EvictEnt;

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static struct {
  int inited;
  char appDir[1100], dataDir[1100], engineDir[1100];
  long long installBytes, modelsBytes, dataBytes, cacheBytes, prevBytes, engineStateBytes, engineWindowBytes;
  long long engineCeiling;
  long long reservedBytes, peakTotalBytes, netRxBytes;
  long long testFsFree;
  int previewsPaused, torrentFallback, orphanedCleaned, evictions;
  SbProtFn protCb;
  SbShrinkFn shrinkCb;
} B = { .testFsFree = -1 };

static int ends_with(const char *s, const char *suf) {
  size_t ls = strlen(s), lf = strlen(suf);
  return ls >= lf && strcmp(s + ls - lf, suf) == 0;
}

static long long fs_free_at(const char *dir) {
  if (B.testFsFree >= 0) return B.testFsFree;
  if (!dir || !*dir) return -1;
#ifdef _WIN32
  ULARGE_INTEGER avail;
  if (GetDiskFreeSpaceExA(dir, &avail, NULL, NULL)) return (long long)avail.QuadPart;
  return -1;
#else
  struct statvfs v;
  if (statvfs(dir, &v) == 0) return (long long)v.f_bavail * (long long)v.f_frsize;
  return -1;
#endif
}

static long long total_locked(void) {
  long long eng = B.engineStateBytes + (B.engineWindowBytes > B.engineCeiling ? B.engineWindowBytes : B.engineCeiling);
  /* Count actual active torrent disk files + reserved window budget without double counting:
     if actual engine dir files exceed window, use actual; when engineDir is active with windowCeiling > 0, reserve ceiling */
  if (B.engineWindowBytes > B.engineCeiling) eng = B.engineStateBytes + B.engineWindowBytes;
  long long t = B.installBytes + B.modelsBytes + B.dataBytes + B.cacheBytes + B.prevBytes + eng + B.reservedBytes;
  if (t > B.peakTotalBytes) B.peakTotalBytes = t;
  return t;
}

static int evict_cmp(const void *a, const void *b) {
  const EvictEnt *x = a, *y = b;
  if (x->cat != y->cat) return x->cat == SB_BUD_PREV ? -1 : 1; /* PREV before CACHE */
  if (x->mtime != y->mtime) return x->mtime < y->mtime ? -1 : 1;
  return strcmp(x->path, y->path);
}

static void walk_dir(const char *dir, int cleanTmp, int catHint, long long *sum,
                     EvictEnt **ents, int *nEnt, int *capEnt) {
  DIR *d = opendir(dir);
  if (!d) return;
  struct dirent *e;
  while ((e = readdir(d))) {
    if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
    char p[1400];
    snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
    struct stat st;
#ifdef _WIN32
    if (stat(p, &st)) continue;
#else
    if (lstat(p, &st)) continue;
#endif
    if (S_ISDIR(st.st_mode)) {
      int sub = catHint;
      if (catHint == SB_BUD_DATA) {
        if (!strcmp(e->d_name, "cache")) sub = SB_BUD_CACHE;
        else if (!strcmp(e->d_name, "prev")) sub = SB_BUD_PREV;
        else if (!strcmp(e->d_name, "engine")) sub = SB_BUD_ENGINE;
      } else if (catHint == SB_BUD_CACHE && !strcmp(e->d_name, "engine-state")) {
        sub = SB_BUD_ENGINE;
      }
      walk_dir(p, cleanTmp, sub, NULL, ents, nEnt, capEnt);
      continue;
    }
    if (!S_ISREG(st.st_mode)) continue;
    if (cleanTmp && (ends_with(e->d_name, ".tmp") || ends_with(e->d_name, ".swap") || ends_with(e->d_name, ".part"))) {
      if (remove(p) == 0) B.orphanedCleaned++;
      continue;
    }
    long long sz = (long long)st.st_size;
    if (sum) {
      *sum += sz;
    } else {
      if (catHint == SB_BUD_CACHE) B.cacheBytes += sz;
      else if (catHint == SB_BUD_PREV) B.prevBytes += sz;
      else if (catHint == SB_BUD_ENGINE) {
        if (strstr(p, "engine-state")) B.engineStateBytes += sz;
        else B.engineWindowBytes += sz;
      } else {
        B.dataBytes += sz;
      }
      if (ents && (catHint == SB_BUD_CACHE || catHint == SB_BUD_PREV)) {
        if (*nEnt == *capEnt) {
          int nc = *capEnt ? *capEnt * 2 : 256;
          EvictEnt *ne = realloc(*ents, (size_t)nc * sizeof *ne);
          if (!ne) continue;
          *ents = ne; *capEnt = nc;
        }
        EvictEnt *ev = &(*ents)[(*nEnt)++];
        snprintf(ev->path, sizeof ev->path, "%s", p);
        ev->mtime = st.st_mtime;
        ev->size = sz;
        ev->cat = catHint;
      }
    }
  }
  closedir(d);
}

static void reconcile_locked(int cleanTmp, EvictEnt **ents, int *nEnt, int *capEnt) {
  B.dataBytes = 0; B.cacheBytes = 0; B.prevBytes = 0; B.engineStateBytes = 0; B.engineWindowBytes = 0;
  if (B.dataDir[0]) walk_dir(B.dataDir, cleanTmp, SB_BUD_DATA, NULL, ents, nEnt, capEnt);
  if (B.engineDir[0] && (!B.dataDir[0] || strncmp(B.engineDir, B.dataDir, strlen(B.dataDir)) != 0)) {
    long long ew = 0;
    walk_dir(B.engineDir, 0, SB_BUD_ENGINE, &ew, NULL, NULL, NULL);
    B.engineWindowBytes += ew;
  }
  (void)total_locked();
}

static void add_cat_delta(int cat, long long delta) {
  long long *p = NULL;
  switch (cat) {
    case SB_BUD_INSTALL: p = &B.installBytes; break;
    case SB_BUD_MODELS:  p = &B.modelsBytes; break;
    case SB_BUD_DATA:    p = &B.dataBytes; break;
    case SB_BUD_CACHE:   p = &B.cacheBytes; break;
    case SB_BUD_PREV:    p = &B.prevBytes; break;
    case SB_BUD_ENGINE:  p = &B.engineWindowBytes; break;
    default: return;
  }
  *p += delta;
  if (*p < 0) *p = 0;
}

static int is_protected_file(const char *path, const char *protPath) {
  if (protPath && *protPath && !strcmp(path, protPath)) return 1;
  const char *slash = strrchr(path, '/');
  const char *base = slash ? slash + 1 : path;
  if (B.protCb && B.protCb(base)) return 1;
  return 0;
}

static void shed_locked(long long neededExtra, const char *protPath) {
  long long cur = total_locked();
  long long fsFree = fs_free_at(B.dataDir);
  int overCap = (cur + neededExtra) > SB_STORAGE_CAP_BYTES;
  int lowFs = (fsFree >= 0) && ((fsFree - neededExtra) < SB_FS_MARGIN_BYTES);
  if (!overCap && !lowFs) return;

  B.previewsPaused = 1;
  EvictEnt *ents = NULL; int nEnt = 0, capEnt = 0;
  reconcile_locked(0, &ents, &nEnt, &capEnt);
  if (nEnt > 1) qsort(ents, (size_t)nEnt, sizeof *ents, evict_cmp);

  for (int i = 0; i < nEnt; i++) {
    cur = total_locked();
    fsFree = fs_free_at(B.dataDir);
    overCap = (cur + neededExtra) > SB_STORAGE_CAP_BYTES;
    lowFs = (fsFree >= 0) && ((fsFree - neededExtra) < SB_FS_MARGIN_BYTES);
    if (!overCap && !lowFs) break;
    if (is_protected_file(ents[i].path, protPath)) continue;
    if (remove(ents[i].path) == 0) {
      add_cat_delta(ents[i].cat, -ents[i].size);
      if (B.testFsFree >= 0) B.testFsFree += ents[i].size;
      B.evictions++;
    }
  }
  free(ents);

  /* Still tight after pruning PREV and CACHE: request engine window shrink */
  cur = total_locked();
  fsFree = fs_free_at(B.dataDir);
  overCap = (cur + neededExtra) > SB_STORAGE_CAP_BYTES;
  lowFs = (fsFree >= 0) && ((fsFree - neededExtra) < SB_FS_MARGIN_BYTES);
  if ((overCap || lowFs) && (B.engineCeiling > 0 || B.engineWindowBytes > 0)) {
    long long avail = SB_STORAGE_CAP_BYTES - (cur - B.engineCeiling) - neededExtra;
    if (fsFree >= 0) {
      long long fsAv = fsFree - SB_FS_MARGIN_BYTES - neededExtra + B.engineCeiling;
      if (fsAv < avail) avail = fsAv;
    }
    if (avail < 0) avail = 0;
    if (avail < B.engineCeiling) B.engineCeiling = avail;
    if (B.shrinkCb) {
      SbShrinkFn cb = B.shrinkCb;
      pthread_mutex_unlock(&mu);
      cb(avail);
      pthread_mutex_lock(&mu);
    }
  }
}

void budget_init(const char *appRootDir, const char *dataDir) {
  pthread_mutex_lock(&mu);
  B.inited = 1;
  snprintf(B.appDir, sizeof B.appDir, "%s", appRootDir ? appRootDir : "");
  snprintf(B.dataDir, sizeof B.dataDir, "%s", dataDir ? dataDir : "");
  B.orphanedCleaned = 0; B.evictions = 0; B.previewsPaused = 0; B.torrentFallback = 0;
  if (B.appDir[0] && B.installBytes == 0 && B.modelsBytes == 0) {
    long long ib = 0, mb = 0;
    char md[1200]; snprintf(md, sizeof md, "%s/assets/models", B.appDir);
    struct stat st;
    if (stat(md, &st) == 0 && S_ISDIR(st.st_mode)) walk_dir(md, 0, SB_BUD_MODELS, &mb, NULL, NULL, NULL);
    walk_dir(B.appDir, 0, SB_BUD_INSTALL, &ib, NULL, NULL, NULL);
    if (ib >= mb) ib -= mb;
    B.installBytes = ib;
    B.modelsBytes = mb;
  }
  reconcile_locked(1, NULL, NULL, NULL);
  pthread_mutex_unlock(&mu);
}

void budget_set_install_bytes(long long installBytes, long long modelBytes) {
  pthread_mutex_lock(&mu);
  B.installBytes = installBytes > 0 ? installBytes : 0;
  B.modelsBytes = modelBytes > 0 ? modelBytes : 0;
  (void)total_locked();
  pthread_mutex_unlock(&mu);
}

int budget_load_manifest(const char *manifestPath) {
  FILE *f = manifestPath ? fopen(manifestPath, "rb") : NULL;
  if (!f) return 0;
  char buf[4096]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f); buf[n] = 0;
  cJSON *j = cJSON_Parse(buf);
  if (!j) return 0;
  cJSON *ib = cJSON_GetObjectItemCaseSensitive(j, "installBytes");
  cJSON *mb = cJSON_GetObjectItemCaseSensitive(j, "modelsBytes");
  long long iVal = cJSON_IsNumber(ib) ? (long long)ib->valuedouble : 0;
  long long mVal = cJSON_IsNumber(mb) ? (long long)mb->valuedouble : 0;
  cJSON_Delete(j);
  if (iVal > 0 || mVal > 0) { budget_set_install_bytes(iVal, mVal); return 1; }
  return 0;
}

void budget_set_prot_cb(SbProtFn fn) { pthread_mutex_lock(&mu); B.protCb = fn; pthread_mutex_unlock(&mu); }
void budget_set_shrink_cb(SbShrinkFn fn) { pthread_mutex_lock(&mu); B.shrinkCb = fn; pthread_mutex_unlock(&mu); }
void budget_set_test_fs_free(long long freeBytes) { pthread_mutex_lock(&mu); B.testFsFree = freeBytes; pthread_mutex_unlock(&mu); }

void budget_set_engine_dir(const char *engineDir, long long windowCeilingBytes) {
  pthread_mutex_lock(&mu);
  snprintf(B.engineDir, sizeof B.engineDir, "%s", engineDir ? engineDir : "");
  B.engineCeiling = windowCeilingBytes > 0 ? windowCeilingBytes : 0;
  reconcile_locked(0, NULL, NULL, NULL);
  if (B.engineCeiling > 0 && total_locked() > SB_STORAGE_CAP_BYTES) {
    shed_locked(0, NULL);
  }
  pthread_mutex_unlock(&mu);
}

void budget_reconcile(void) {
  pthread_mutex_lock(&mu);
  reconcile_locked(1, NULL, NULL, NULL);
  if (total_locked() > SB_STORAGE_CAP_BYTES) shed_locked(0, NULL);
  long long capAvail = SB_STORAGE_CAP_BYTES - total_locked();
  B.previewsPaused = (capAvail < (24LL << 20));
  pthread_mutex_unlock(&mu);
}

int budget_reserve(int cat, long long peakExtraBytes, const char *protectPath) {
  if (peakExtraBytes < 0) peakExtraBytes = 0;
  pthread_mutex_lock(&mu);
  shed_locked(peakExtraBytes, protectPath);
  long long cur = total_locked();
  long long fsFree = fs_free_at(B.dataDir);
  int overCap = (cur + peakExtraBytes) > SB_STORAGE_CAP_BYTES;
  int lowFs = (fsFree >= 0) && ((fsFree - peakExtraBytes) < SB_FS_MARGIN_BYTES);
  if (cat != SB_BUD_DATA && (overCap || lowFs)) {
    if (cat == SB_BUD_ENGINE) B.torrentFallback = 1;
    pthread_mutex_unlock(&mu);
    return 0;
  }
  B.reservedBytes += peakExtraBytes;
  (void)total_locked();
  pthread_mutex_unlock(&mu);
  return 1;
}

void budget_release(int cat, long long reservedBytes, long long netDiskDeltaBytes) {
  pthread_mutex_lock(&mu);
  if (reservedBytes > 0) {
    B.reservedBytes -= reservedBytes;
    if (B.reservedBytes < 0) B.reservedBytes = 0;
  }
  if (netDiskDeltaBytes != 0) add_cat_delta(cat, netDiskDeltaBytes);
  long long capRem = SB_STORAGE_CAP_BYTES - total_locked();
  if (capRem > (48LL << 20)) B.previewsPaused = 0;
  pthread_mutex_unlock(&mu);
}

void budget_note_net_rx(long long bytes) {
  if (bytes <= 0) return;
  pthread_mutex_lock(&mu);
  B.netRxBytes += bytes;
  pthread_mutex_unlock(&mu);
}

long long budget_available_for(int cat, int respectMargin) {
  pthread_mutex_lock(&mu);
  long long cur = total_locked();
  if (cat == SB_BUD_ENGINE) {
    long long ew = B.engineWindowBytes > B.engineCeiling ? B.engineWindowBytes : B.engineCeiling;
    cur -= ew; /* caller asks total room re-allocatable to engine window */
  }
  long long capLeft = SB_STORAGE_CAP_BYTES - cur;
  long long fsFree = fs_free_at(cat == SB_BUD_ENGINE && B.engineDir[0] ? B.engineDir : B.dataDir);
  if (fsFree >= 0) {
    long long margin = respectMargin ? SB_FS_MARGIN_BYTES : 0;
    long long fsLeft = fsFree - margin;
    if (fsLeft < capLeft) capLeft = fsLeft;
  }
  if (capLeft < 0) capLeft = 0;
  pthread_mutex_unlock(&mu);
  return capLeft;
}

long long budget_max_torrent_bytes(long long minFloorBytes) {
  long long av = budget_available_for(SB_BUD_ENGINE, 1);
  if (av < minFloorBytes) {
    /* Try shedding non-critical PREV and CACHE first to reclaim room cleanly */
    pthread_mutex_lock(&mu);
    shed_locked(minFloorBytes, NULL);
    pthread_mutex_unlock(&mu);
    av = budget_available_for(SB_BUD_ENGINE, 1);
  }
  pthread_mutex_lock(&mu);
  B.torrentFallback = (av < minFloorBytes);
  pthread_mutex_unlock(&mu);
  return av >= minFloorBytes ? av : 0;
}

int budget_previews_allowed(void) {
  pthread_mutex_lock(&mu);
  int paused = B.previewsPaused;
  long long tot = total_locked();
  pthread_mutex_unlock(&mu);
  if (paused || tot > SB_STORAGE_CAP_BYTES - (20LL << 20)) return 0;
  return 1;
}

int budget_torrent_fallback(void) {
  pthread_mutex_lock(&mu);
  int r = B.torrentFallback;
  pthread_mutex_unlock(&mu);
  return r;
}

void budget_report(SbBudgetReport *out) {
  if (!out) return;
  pthread_mutex_lock(&mu);
  memset(out, 0, sizeof *out);
  out->install_bytes = B.installBytes;
  out->models_bytes = B.modelsBytes;
  out->data_bytes = B.dataBytes;
  out->cache_bytes = B.cacheBytes;
  out->prev_bytes = B.prevBytes;
  out->engine_bytes = B.engineStateBytes + (B.engineWindowBytes > B.engineCeiling ? B.engineWindowBytes : B.engineCeiling);
  out->reserved_bytes = B.reservedBytes;
  out->total_bytes = total_locked();
  out->peak_total_bytes = B.peakTotalBytes;
  out->cap_bytes = SB_STORAGE_CAP_BYTES;
  out->fs_free_bytes = fs_free_at(B.dataDir);
  out->net_rx_bytes = B.netRxBytes;
  out->previews_paused = B.previewsPaused;
  out->torrent_fallback_http = B.torrentFallback;
  out->orphaned_tmp_cleaned = B.orphanedCleaned;
  out->evictions = B.evictions;
  pthread_mutex_unlock(&mu);
}
