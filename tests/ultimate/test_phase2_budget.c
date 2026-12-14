/* Phase 2 Acceptance Test: 500 MB (500,000,000 B) unified dynamic storage budget,
   concurrent atomic reservations, crash reconciliation, pressure shedding, and HTTP fallback. */
#include "core/storage_budget.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <pthread.h>
#include <unistd.h>
#ifdef _WIN32
#include <direct.h>
#define MKDIR(d) _mkdir(d)
#else
#define MKDIR(d) mkdir(d, 0755)
#endif

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static void write_dummy(const char *path, size_t len, char fill) {
  FILE *f = fopen(path, "wb");
  if (!f) return;
  char blk[4096]; memset(blk, fill, sizeof blk);
  while (len > 0) {
    size_t n = len > sizeof blk ? sizeof blk : len;
    fwrite(blk, 1, n, f);
    len -= n;
  }
  fclose(f);
}

static void rm_rf(const char *dir) {
  char cmd[1400];
#ifdef _WIN32
  snprintf(cmd, sizeof cmd, "rmdir /s /q \"%s\" 2>NUL", dir);
#else
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
#endif
  (void)system(cmd);
}

static long long shrinkCalledTo = -1;
static void on_shrink(long long maxBytes) { shrinkCalledTo = maxBytes; }

static int prot_check(const char *base) { return strcmp(base, "pinned_thumb") == 0; }

typedef struct { char dir[512]; int tid; } ThrArg;
static void *concurrent_writer(void *arg) {
  ThrArg *ta = arg;
  for (int i = 0; i < 20; i++) {
    char p[700]; snprintf(p, sizeof p, "%s/cache/loc/item_%d_%d.json", ta->dir, ta->tid, i);
    long long sz = 64 * 1024;
    if (budget_reserve(SB_BUD_CACHE, sz, p)) {
      write_dummy(p, (size_t)sz, 'A' + ta->tid);
      budget_release(SB_BUD_CACHE, sz, sz);
    }
  }
  return NULL;
}

int main(void) {
  const char *root = "build/ultimate-host/test_budget_tmp";
  rm_rf(root);
  MKDIR("build"); MKDIR("build/ultimate-host"); MKDIR(root);
  char dCache[512], dLoc[512], dPg[512], dEngSt[512], dPrev[512], dEng[512];
  snprintf(dCache, sizeof dCache, "%s/cache", root);
  snprintf(dLoc, sizeof dLoc, "%s/cache/loc", root);
  snprintf(dPg, sizeof dPg, "%s/cache/pg", root);
  snprintf(dEngSt, sizeof dEngSt, "%s/cache/engine-state", root);
  snprintf(dPrev, sizeof dPrev, "%s/prev", root);
  snprintf(dEng, sizeof dEng, "%s/engine", root);
  MKDIR(dCache); MKDIR(dLoc); MKDIR(dPg); MKDIR(dEngSt); MKDIR(dPrev); MKDIR(dEng);

  /* Critical user files + orphan temp files left by simulated crash */
  char pState[512], pOrphan1[512], pOrphan2[512], pPin[512], pOldCache[512], pPrev1[512];
  snprintf(pState, sizeof pState, "%s/state.json", root);
  snprintf(pOrphan1, sizeof pOrphan1, "%s/state.json.99.tmp", root);
  snprintf(pOrphan2, sizeof pOrphan2, "%s/prev/abc.sp.tmp", root);
  snprintf(pPin, sizeof pPin, "%s/cache/pinned_thumb", root);
  snprintf(pOldCache, sizeof pOldCache, "%s/cache/old_blob", root);
  snprintf(pPrev1, sizeof pPrev1, "%s/prev/old_prev.sp", root);

  write_dummy(pState, 4096, 'S');
  write_dummy(pOrphan1, 1024 * 1024, 'X');
  write_dummy(pOrphan2, 512 * 1024, 'Y');
  write_dummy(pPin, 2 * 1024 * 1024, 'P');
  write_dummy(pOldCache, 100 * 1024 * 1024, 'C');
  write_dummy(pPrev1, 80 * 1024 * 1024, 'V');

  budget_set_test_fs_free(2000LL * 1024 * 1024); /* 2 GB free on FS */
  budget_init("", root);
  /* Simulate realistic Ultimate Alpha 10.0.0 base install (24 MB) + models (34 MB) */
  budget_set_install_bytes(24LL * 1024 * 1024, 34LL * 1024 * 1024);
  budget_set_prot_cb(prot_check);
  budget_set_shrink_cb(on_shrink);
  budget_reconcile();

  SbBudgetReport rep;
  budget_report(&rep);
  CHECK(rep.orphaned_tmp_cleaned == 2);
  CHECK(access(pOrphan1, F_OK) != 0);
  CHECK(access(pState, F_OK) == 0);
  CHECK(rep.total_bytes < SB_STORAGE_CAP_BYTES);

  /* Concurrent threads writing simultaneously must never breach 500,000,000 bytes */
  pthread_t th[4]; ThrArg ta[4];
  for (int i = 0; i < 4; i++) {
    snprintf(ta[i].dir, sizeof ta[i].dir, "%s", root);
    ta[i].tid = i;
    CHECK(pthread_create(&th[i], NULL, concurrent_writer, &ta[i]) == 0);
  }
  for (int i = 0; i < 4; i++) pthread_join(th[i], NULL);
  budget_report(&rep);
  CHECK(rep.peak_total_bytes <= SB_STORAGE_CAP_BYTES);

  /* Set engine window dynamically bounded by budget, then push pressure */
  long long engRoom = budget_max_torrent_bytes(24LL * 1024 * 1024);
  CHECK(engRoom >= 24LL * 1024 * 1024);
  budget_set_engine_dir(dEng, engRoom);
  budget_report(&rep);
  CHECK(rep.total_bytes <= SB_STORAGE_CAP_BYTES);

  /* Request large preview cache write that triggers pressure shedding: PREV evicted before pinned cache, engine shrunk */
  int gotPrev = budget_reserve(SB_BUD_PREV, 220LL * 1024 * 1024, NULL);
  if (gotPrev) budget_release(SB_BUD_PREV, 220LL * 1024 * 1024, 0);
  budget_report(&rep);
  CHECK(rep.peak_total_bytes <= SB_STORAGE_CAP_BYTES);
  CHECK(access(pState, F_OK) == 0); /* critical state untouched */
  CHECK(access(pPin, F_OK) == 0);   /* protected thumb preserved */
  CHECK(access(pPrev1, F_OK) != 0); /* unpinned prev evicted first */
  CHECK(shrinkCalledTo >= 0);

  /* Tight floor test: 435+34 MiB = 491.78 MB -> < 9 MB left under 500 MB -> torrent floor triggers HTTP fallback */
  budget_set_install_bytes(435LL * 1024 * 1024, 34LL * 1024 * 1024);
  budget_reconcile();
  long long torMax = budget_max_torrent_bytes(24LL * 1024 * 1024);
  CHECK(torMax == 0);
  CHECK(budget_torrent_fallback() == 1);
  CHECK(budget_previews_allowed() == 0);

  /* Critical data write still works cleanly without corrupting state */
  CHECK(budget_reserve(SB_BUD_DATA, 8192, pState) == 1);
  budget_release(SB_BUD_DATA, 8192, 0);

  /* Network RX tracked strictly separately from disk usage */
  budget_note_net_rx(24LL * 1024 * 1024 * 1024LL);
  budget_report(&rep);
  CHECK(rep.net_rx_bytes == 24LL * 1024 * 1024 * 1024LL);
  if (rep.total_bytes > SB_STORAGE_CAP_BYTES) {
    fprintf(stderr, "DEBUG tot=%lld inst=%lld mod=%lld data=%lld cache=%lld prev=%lld eng=%lld res=%lld\n",
            rep.total_bytes, rep.install_bytes, rep.models_bytes, rep.data_bytes,
            rep.cache_bytes, rep.prev_bytes, rep.engine_bytes, rep.reserved_bytes);
  }
  CHECK(rep.total_bytes <= SB_STORAGE_CAP_BYTES);

  rm_rf(root);
  printf("PASS phase2_budget (final_total=%lld <= %lld, evictions=%d, tmp_cleaned=%d, net_rx_sep=%lld GB)\n",
         rep.total_bytes, rep.cap_bytes, rep.evictions, rep.orphaned_tmp_cleaned,
         rep.net_rx_bytes / (1024LL * 1024 * 1024));
  return 0;
}
