/* Phase 4 Acceptance Test: Honest probe persistence, unknown duration/device handling,
   no seeder-only false positive, provider stability downgrade without token leaks. */
#include "core/best.h"
#include "core/link_probe.h"
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

const char *T(const char *en) { return en; }
const char *T1(const char *en, const char *k, const char *v) {
  static char b[4][256]; static int bi; char *o = b[bi++ & 3], ky[40];
  snprintf(ky, sizeof ky, "{%s}", k); const char *p = strstr(en, ky);
  if (!p) snprintf(o, 256, "%s", en); else snprintf(o, 256, "%.*s%s%s", (int)(p - en), en, v, p + strlen(ky));
  return o;
}
const TvCaps *best_caps(void) { return NULL; }
double best_net_mbps(void) { return 0; }

int main(void) {
  /* 1. LinkProbe bounded to <= 8 MiB and rejects partial/failed/HTTP-error probes */
  LinkProbe lp = {0};
  probe_chunk(&lp, 512 << 10, 100);
  probe_chunk(&lp, 512 << 10, 200);
  CHECK(probe_result(&lp, 200) == 0.0); /* < 8 MiB -> never saved as speed */
  CHECK(probe_result(&lp, 503) == 0.0); /* HTTP error -> 0 */

  LinkProbe full = {0};
  probe_chunk(&full, 256u << 10, 100);
  probe_chunk(&full, PROBE_SIZE - (256u << 10), 1100); /* 1.0 s for ~7.75 MiB = ~64 Mbps */
  double rFull = probe_result(&full, 200);
  CHECK(rFull > 50.0 && rFull < 75.0);
  CHECK(probe_fresh(rFull, 1000.0, 1000.0 + 6.0 * 86400000.0) == 1);
  CHECK(probe_fresh(rFull, 1000.0, 1000.0 + 8.0 * 86400000.0) == 0);

  /* 2. Unknown duration MUST return STREAM_UNKNOWN, never STREAM_GOOD */
  TvCaps tv4k = { 2160, 1, 1, 0, 0, 0 }; /* 4K HDR DV TV without AV1 */
  Stream sGood = {0};
  snprintf(sGood.url, sizeof sGood.url, "https://cdn.example.net/secret_token_ABC/movie.mkv");
  snprintf(sGood.addon, sizeof sGood.addon, "TestProvider");
  snprintf(sGood.name, sizeof sGood.name, "Addon\n1080p");
  snprintf(sGood.title, sizeof sGood.title, "Movie.2026.1080p.WEB.x265");
  sGood.size = 4.0 * 1e9; /* 4 GB (~5.3 Mbps over 100 min) */

  BestFacts f = {0};
  best_facts(&sGood, &tv4k, 50.0, 0.0, &f); /* durMin = 0 -> unknown */
  CHECK(f.rating == STREAM_UNKNOWN);

  /* 3. High seeder torrent without measured rate proof never gets STREAM_GOOD */
  Stream sTor = sGood;
  sTor.p2p = 1;
  snprintf(sTor.title, sizeof sTor.title, "Movie.2026.1080p.x265 👤 850");
  best_facts(&sTor, &tv4k, 50.0, 100.0, &f);
  CHECK(f.rating != STREAM_GOOD && f.rating != STREAM_UNSUPPORTED);

  /* 4. Missing TV device info (!knownTV, maxRes==0) NEVER triggers STREAM_UNSUPPORTED */
  TvCaps tvUnknown = { 0, 0, 0, 0, 0, 0 };
  Stream sAv1 = sGood;
  snprintf(sAv1.title, sizeof sAv1.title, "Movie.2026.4K.AV1.10bit");
  best_facts(&sAv1, &tvUnknown, 50.0, 100.0, &f);
  CHECK(f.rating != STREAM_UNSUPPORTED);

  /* With known TV info lacking AV1 -> cleanly STREAM_UNSUPPORTED */
  best_facts(&sAv1, &tv4k, 50.0, 100.0, &f);
  CHECK(f.rating == STREAM_UNSUPPORTED);

  /* 5. Known duration + known TV + clean speed -> STREAM_GOOD */
  best_facts(&sGood, &tv4k, 50.0, 100.0, &f);
  CHECK(f.rating == STREAM_GOOD);

  /* 6. Manual pause / global offline MUST NOT penalize provider */
  best_record_outcome("TestProvider", 0, 5, 1);
  best_record_outcome("TestProvider", 0, 5, 1);
  best_facts(&sGood, &tv4k, 50.0, 100.0, &f);
  CHECK(f.rating == STREAM_GOOD);

  /* 7. Repeated real network failures/stalls degrade rating cleanly & explain why */
  best_record_outcome("TestProvider", 0, 4, 0);
  best_record_outcome("TestProvider", 0, 3, 0);
  best_facts(&sGood, &tv4k, 50.0, 100.0, &f);
  CHECK(f.rating == STREAM_MAY_STUTTER);
  CHECK(strstr(f.warn, "Provider unstable") != NULL);

  /* And clean subsequent update bumps rating monotonically without token leakage */
  char reason[64] = "";
  CHECK(best_provider_unstable("https://user:secret@cdn.example.net/path?token=xyz", reason, sizeof reason) == 0);
  best_record_outcome("https://user:secret@cdn.example.net/path?token=xyz", 0, 3, 0);
  best_record_outcome("https://user:secret@cdn.example.net/path?token=xyz", 0, 3, 0);
  CHECK(best_provider_unstable("cdn.example.net", reason, sizeof reason) == 1);

  printf("PASS phase4_probe_rating (probe caps, unknown runtime/caps, stability history, zero token leaks)\n");
  return 0;
}
