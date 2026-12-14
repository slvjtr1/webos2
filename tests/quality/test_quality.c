#define _POSIX_C_SOURCE 200809L
#include "core/best.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char tbuf[4][256];
static int tn;
const char *T(const char *en) { return en; }
const char *T1(const char *en, const char *k, const char *v) {
  char *o = tbuf[tn++ & 3], key[40];
  snprintf(key, sizeof key, "{%s}", k);
  const char *p = strstr(en, key);
  if (!p) snprintf(o, 256, "%s", en);
  else snprintf(o, 256, "%.*s%s%s", (int)(p - en), en, v, p + strlen(key));
  return o;
}
const TvCaps *best_caps(void) { return NULL; }
double best_net_mbps(void) { return 0; }

static void set_env(const char *k, const char *v) {
#ifdef _WIN32
  _putenv_s(k, v);
#else
  setenv(k, v, 1);
#endif
}

static Stream mk(const char *name, const char *title, const char *url, int p2p) {
  Stream s;
  memset(&s, 0, sizeof s);
  snprintf(s.name, sizeof s.name, "%s", name);
  snprintf(s.title, sizeof s.title, "%s", title);
  snprintf(s.url, sizeof s.url, "%s", url);
  s.p2p = p2p;
  return s;
}

int main(void) {
  TvCaps c4k = { 2160, 1, 1, 1, 0, 0 }; /* 4K DV+HDR TV, no raw DTS/TrueHD passthrough */

  /* 1. True max 4K mode must NOT silently downgrade a 4K Remux to 1080p when single-shot speedtest is lower */
  Stream s4kRemux = mk("Torrentio", "Movie.2024.2160p.UHD.BluRay.REMUX.DV.HDR10.TrueHD.Atmos.7.1.HEVC\n75 GB", "https://cdn/4k-remux.mkv", 0);
  Stream s1080p   = mk("Torrentio", "Movie.2024.1080p.WEB-DL.DDP5.1.H264\n8 GB", "https://cdn/1080p.mkv", 0);
  const Stream *list1[] = { &s1080p, &s4kRemux };

  set_env("SB_MAX_QUALITY", "1");
  set_env("SB_CLEAN_SOURCE", "1");
  BestRate r1;
  const Stream *p1 = best_pick(list1, 2, 120.0, &c4k, 35.0, &r1);
  assert(p1 == &s4kRemux);

  /* Balanced mode should downgrade to 1080p under 35 Mbps cap */
  set_env("SB_MAX_QUALITY", "0");
  set_env("SB_CLEAN_SOURCE", "0");
  const Stream *p1_bal = best_pick(list1, 2, 120.0, &c4k, 35.0, &r1);
  assert(p1_bal == &s1080p);

  /* 2. Within 4K tier, untouched 4K TrueHD BluRay Remux beats low-bitrate noisy AAC WEBRip */
  Stream s4kNoisy = mk("Torrentio", "Movie.2024.2160p.WEBRip.AAC.x264.YIFY\n6 GB", "https://cdn/4k-yify.mkv", 0);
  const Stream *list2[] = { &s4kNoisy, &s4kRemux };
  set_env("SB_MAX_QUALITY", "1");
  set_env("SB_CLEAN_SOURCE", "1");
  BestRate r2;
  const Stream *p2 = best_pick(list2, 2, 120.0, &c4k, 100.0, &r2);
  assert(p2 == &s4kRemux);

  /* 3. Clean-source scoring prefers clean 10-bit HEVC WEB-DL over noisy HDRip / micro-encode at same 1080p resolution */
  Stream sDirty = mk("Torrentio", "Movie.2024.1080p.HDRip.x264.YTS\n1.6 GB", "https://cdn/hdrip.mkv", 0);
  Stream sClean = mk("Torrentio", "Movie.2024.1080p.WEB-DL.10bit.HEVC.DDP5.1\n12 GB", "https://cdn/webdl.mkv", 0);
  const Stream *list3[] = { &sDirty, &sClean };
  BestRate r3;
  const Stream *p3 = best_pick(list3, 2, 110.0, &c4k, 100.0, &r3);
  assert(p3 == &sClean);

  /* Prefer a sustainable 4K file, then restore the remux on a faster link. */
  Stream light = mk("Direct", "Movie.2160p.WEB-DL.HEVC.DDP5.1", "https://cdn/light.mkv", 0);
  light.size = 12000000000LL;
  s4kRemux.size = 75000000000LL;
  const Stream *tier[] = { &s4kRemux, &light };
  assert(best_pick(tier, 2, 120, &c4k, 35, &r1) == &light);
  assert(best_pick(tier, 2, 120, &c4k, 150, &r1) == &s4kRemux);
  assert(best_pick(tier, 2, 120, &c4k, 10, &r1) == &light);
  assert(best_pick(tier, 2, 120, &c4k, 0, &r1) == &s4kRemux);

  set_env("SB_MAX_QUALITY", "save");
  Stream small = light, unknown = light;
  small.size = 1500000000LL; unknown.size = 0;
  const Stream *copies[] = { &small, &unknown, &s4kRemux, &light, &s1080p };
  assert(best_pick(copies, 5, 120, &c4k, 150, &r1) == &light);
  assert(best_pick(copies, 5, 120, &c4k, 0, &r1) == &light);
  assert(best_pick(tier, 2, 120, &c4k, 150, &r1) == &light);
  assert(best_pick(list1, 2, 120, &c4k, 35, &r1) == &s1080p);
  set_env("SB_MAX_QUALITY", "1");

  /* DV Profile 5 has no compatible base layer on a non-DV TV. */
  TvCaps sdr = { 2160, 0, 0, 0, 0, 0 };
  Stream dv5 = mk("Direct", "Movie.2160p.DV.P5.HEVC", "https://cdn/dv.mkv", 0);
  const Stream *dv[] = { &dv5, &s1080p };
  assert(best_pick(dv, 2, 120, &sdr, 100, &r1) == &s1080p);
  assert(best_pick(dv, 2, 120, &c4k, 100, &r1) == &dv5);

  set_env("SB_MAX_QUALITY", "smart");
  assert(best_pick(list1, 2, 120, &c4k, 100, &r1) == &s1080p);
  assert(best_pick(list1, 2, 120, &c4k, 150, &r1) == &s4kRemux);
  assert(best_pick(list1, 2, 120, &c4k, 5, &r1) == &s1080p);
  assert(best_pick(tier, 2, 120, &c4k, 35, &r1) == &light);
  Stream restored = mk("Direct", "Movie.1080p.Remastered.BluRay.H264.DDP5.1", "https://cdn/restored", 0);
  Stream hdr = mk("Direct", "Movie.1080p.HDR10.WEB-DL.HEVC.10bit.DDP5.1", "https://cdn/hdr", 0);
  Stream plain = mk("Direct", "Movie.1080p.SDR.WEB-DL.H264.DDP5.1", "https://cdn/sdr", 0);
  const Stream *versions[] = { &plain, &hdr, &restored };
  set_env("SB_SOURCE_FILTER", "film");
  assert(best_pick(versions, 3, 120, &c4k, 35, &r1) == &restored);
  set_env("SB_SOURCE_FILTER", "detail");
  assert(best_pick(versions, 3, 120, &c4k, 35, &r1) == &hdr);
  set_env("SB_SOURCE_FILTER", "sdr");
  assert(best_pick(versions, 3, 120, &c4k, 35, &r1) == &plain);
  BestFacts facts;
  /* 9 GB in two hours averages 10 Mbps. Direct streams need 35% spare. */
  Stream direct = mk("Direct", "Movie.1080p.HEVC", "https://cdn/test", 0);
  direct.size = 9000000000LL;
  best_facts(&direct, &c4k, 13.5, 120, &facts);
  assert(facts.rating == STREAM_GOOD);
  best_facts(&direct, &c4k, 13.4, 120, &facts);
  assert(facts.rating == STREAM_MAY_STUTTER);
  best_facts(&direct, &c4k, 9, 120, &facts);
  assert(facts.rating == STREAM_STUTTER);
  best_facts(&direct, &c4k, 0, 120, &facts);
  assert(facts.rating == STREAM_UNKNOWN);
  best_facts(&direct, NULL, 20, 120, &facts);
  assert(facts.rating == STREAM_UNKNOWN);
  best_facts(&dv5, &sdr, 100, 120, &facts);
  assert(facts.rating == STREAM_UNSUPPORTED && facts.out);
  best_facts(&plain, &c4k, 100, 120, &facts);
  assert(facts.rating == STREAM_UNKNOWN);
  best_facts(&s1080p, &c4k, 100, 120, &facts);
  assert(facts.rating == STREAM_GOOD);
  Stream torrent = mk("Torrent", "Movie.1080p 8 GB 0 seeds", "", 1);
  best_facts(&torrent, &c4k, 100, 120, &facts);
  assert(facts.rating == STREAM_STUTTER);
  torrent = mk("Torrent", "Movie.1080p 8 GB 100 seeds", "", 1);
  best_facts(&torrent, &c4k, 100, 120, &facts);
  assert(facts.rating == STREAM_UNKNOWN);
  best_facts(&direct, &c4k, 100, 0, &facts);
  assert(facts.rating == STREAM_UNKNOWN);
  Stream eight = mk("Direct", "Movie.4320p.HEVC 20 GB", "https://cdn/8k", 0);
  best_facts(&eight, &c4k, 100, 120, &facts);
  assert(facts.rating == STREAM_UNSUPPORTED);
  Stream binary = mk("Direct", "Movie.1080p.HEVC 9 GiB", "https://cdn/gib", 0);
  best_facts(&binary, &c4k, 10.5, 120, &facts);
  assert(facts.rating == STREAM_STUTTER);
  Stream decimal = mk("Direct", "Movie.1080p.HEVC 9 GB", "https://cdn/gb", 0);
  best_facts(&decimal, &c4k, 13.5, 120, &facts);
  assert(facts.rating == STREAM_GOOD);
  const Stream *uncertain[] = { &unknown, &s1080p };
  assert(best_pick(uncertain, 2, 120, &c4k, 55, &r1) == &s1080p);
  Stream link = mk("External", "Watch online", "", 0);
  best_facts(&link, &c4k, 100, 120, &facts);
  assert(facts.rating == STREAM_UNRATED);
  puts("PASS source labels, bandwidth boundaries, missing data, torrent and codec cases");
  printf("PASS resolution, DV fallback, peak headroom, detail, restoration and SDR\n");
  return 0;
}
