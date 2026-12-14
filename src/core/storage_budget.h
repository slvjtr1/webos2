/* Unified dynamic storage budget manager (500 MB = 500,000,000 byte total ceiling).
   Strictly tracks disk storage separately from RAM, accounts for installed files + local models +
   user data + all caches + seek previews + active torrent cache + atomic .tmp write overhead. */
#ifndef SB_STORAGE_BUDGET_H
#define SB_STORAGE_BUDGET_H

#include <stddef.h>

#define SB_STORAGE_CAP_BYTES    500000000LL
#define SB_BASE_APP_TARGET      200000000LL
#define SB_FS_MARGIN_BYTES      (32LL * 1024 * 1024)

enum {
  SB_BUD_INSTALL = 0,
  SB_BUD_MODELS  = 1,
  SB_BUD_DATA    = 2, /* Critical: state.json, profiles, auth, watch history, logs (never evicted) */
  SB_BUD_CACHE   = 3, /* Evictable: cache, cache/loc, cache/pg */
  SB_BUD_PREV    = 4, /* Evictable first: prev */
  SB_BUD_ENGINE  = 5, /* Dynamic: cache/engine-state + active torrent window */
};

typedef struct {
  long long install_bytes;
  long long models_bytes;
  long long data_bytes;
  long long cache_bytes;
  long long prev_bytes;
  long long engine_bytes;
  long long reserved_bytes;
  long long total_bytes;
  long long peak_total_bytes;
  long long cap_bytes;
  long long fs_free_bytes;
  long long net_rx_bytes; /* Kept strictly separate from disk usage */
  int previews_paused;
  int torrent_fallback_http;
  int orphaned_tmp_cleaned;
  int evictions;
} SbBudgetReport;

typedef int (*SbProtFn)(const char *basename);
typedef void (*SbShrinkFn)(long long maxEngineBytes);

void      budget_init(const char *appRootDir, const char *dataDir);
void      budget_set_install_bytes(long long installBytes, long long modelBytes);
int       budget_load_manifest(const char *manifestPath);
void      budget_set_prot_cb(SbProtFn fn);
void      budget_set_shrink_cb(SbShrinkFn fn);
void      budget_set_engine_dir(const char *engineDir, long long windowCeilingBytes);
void      budget_set_test_fs_free(long long freeBytes); /* <0 uses real statvfs/GetDiskFreeSpaceEx */

void      budget_reconcile(void);
int       budget_reserve(int cat, long long peakExtraBytes, const char *protectPath);
void      budget_release(int cat, long long reservedBytes, long long netDiskDeltaBytes);
void      budget_note_net_rx(long long bytes);

long long budget_available_for(int cat, int respectMargin);
long long budget_max_torrent_bytes(long long minFloorBytes);
int       budget_previews_allowed(void);
int       budget_torrent_fallback(void);
void      budget_report(SbBudgetReport *out);

#endif
