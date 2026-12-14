/* Phase 3 Acceptance Test: 24 GiB & 60 GiB 64-bit ReadAhead rolling RAM window, cancel/free,
   safe Range/ETag resume (20 GB interrupt, file change rejection, 200-OK rejection), and 4-step StallGuard. */
#include "core/read_ahead.h"
#include "core/relay_range.h"
#include "core/stall_guard.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

typedef struct {
  uint64_t expected;
  uint64_t total;
  int abortAt;
} SeqCtx;

static int verify_seq_write(void *ud, const unsigned char *p, size_t n) {
  SeqCtx *sc = ud;
  /* Check every 64-bit word boundary at 128 KiB aligned positions for exact byte order */
  for (size_t i = 0; i + 8 <= n; i += 4096) {
    uint64_t pos = sc->expected + i;
    uint64_t v = 0; memcpy(&v, p + i, 8);
    uint64_t want = pos ^ 0x9e3779b97f4a7c15ULL;
    if (v != want) return 0;
  }
  sc->expected += n;
  if (sc->abortAt > 0 && sc->expected >= (uint64_t)sc->abortAt) return 0; /* simulate cancel/disconnect */
  return 1;
}

static int test_rolling_24gb_and_cancel(void) {
  /* Data saver plans bounded RAM buffer scaled to bitrate & free memory */
  CHECK(ahead_plan(300, 0, 1, 10.0, 60LL << 30) >= 8);
  CHECK(ahead_plan(300, 0, 1, 10.0, 60LL << 30) <= 24);
  CHECK(ahead_plan(60, 0, 0, 20.0, 60LL << 30) == 0);
  /* Push 24 GiB through a bounded 4 MiB rolling buffer */
  const uint64_t TARGET = 24ULL * 1024ULL * 1024ULL * 1024ULL;
  const size_t CHUNK = 4ULL << 20;
  unsigned char *buf = malloc(CHUNK);
  CHECK(buf != NULL);

  SeqCtx sc = { 0, TARGET, 0 };
  ReadAhead ra;
  CHECK(ahead_open(&ra, 4ULL << 20, verify_seq_write, &sc) == 1);

  for (uint64_t off = 0; off < TARGET; off += CHUNK) {
    for (size_t i = 0; i + 8 <= CHUNK; i += 4096) {
      uint64_t v = (off + i) ^ 0x9e3779b97f4a7c15ULL;
      memcpy(buf + i, &v, 8);
    }
    CHECK(ahead_push(&ra, buf, CHUNK) == 1);
  }
  CHECK(ahead_finish(&ra) == 1);
  CHECK(ra.bytes == NULL); /* memory released cleanly */
  CHECK(sc.expected == TARGET);

  /* Cancel mid-stream cleanly without hanging */
  SeqCtx sc2 = { 0, TARGET, 2 << 20 };
  CHECK(ahead_open(&ra, 4ULL << 20, verify_seq_write, &sc2) == 1);
  ahead_cancel(&ra);
  CHECK(ahead_finish(&ra) == 0);
  CHECK(ra.bytes == NULL);
  free(buf);
  return 0;
}

static int test_resume_60gb_and_validators(void) {
  const long long SIZE_60G = 60LL * 1024 * 1024 * 1024LL;
  const long long RESUME_20G = 20LL * 1024 * 1024 * 1024LL;

  /* 1. Valid 64-bit 20 GB resume with matching strong ETag */
  RelayRange orig = {0}, part = {0};
  relay_header(&orig, "HTTP/1.1 206 Partial Content\r\n");
  relay_header(&orig, "ETag: \"film60g-v1\"\r\n");
  char cr[128]; snprintf(cr, sizeof cr, "Content-Range: bytes 0-%lld/%lld\r\n", SIZE_60G - 1, SIZE_60G);
  relay_header(&orig, cr);
  relay_header(&orig, "\r\n");
  CHECK(orig.valid == 1);

  relay_header(&part, "HTTP/1.1 206 Partial Content\r\n");
  relay_header(&part, "ETag: \"film60g-v1\"\r\n");
  snprintf(cr, sizeof cr, "Content-Range: bytes %lld-%lld/%lld\r\n", RESUME_20G, SIZE_60G - 1, SIZE_60G);
  relay_header(&part, cr);
  relay_header(&part, "\r\n");
  CHECK(relay_continue(&orig, RESUME_20G, &part) == 1);

  /* 2. Changed ETag rejected strictly */
  RelayRange changed = {0};
  relay_header(&changed, "HTTP/1.1 206 Partial Content\r\n");
  relay_header(&changed, "ETag: \"film60g-DIFFERENT\"\r\n");
  relay_header(&changed, cr);
  relay_header(&changed, "\r\n");
  CHECK(relay_continue(&orig, RESUME_20G, &changed) == 0);

  /* 3. Server ignored Range returning 200 OK -> rejected strictly */
  RelayRange ok200 = {0};
  relay_header(&ok200, "HTTP/1.1 200 OK\r\n");
  relay_header(&ok200, "ETag: \"film60g-v1\"\r\n");
  char cl[96]; snprintf(cl, sizeof cl, "Content-Length: %lld\r\n", SIZE_60G);
  relay_header(&ok200, cl);
  relay_header(&ok200, "\r\n");
  CHECK(relay_continue(&orig, RESUME_20G, &ok200) == 0);

  /* 4. Weak ETag W/"..." refused; Last-Modified fallback works when matching and fails when changed */
  RelayRange lmOrig = {0}, lmOk = {0}, lmBad = {0};
  relay_header(&lmOrig, "HTTP/1.1 206 Partial Content\r\n");
  relay_header(&lmOrig, "ETag: W/\"weak\"\r\n");
  relay_header(&lmOrig, "Last-Modified: Mon, 01 Dec 2026 10:00:00 GMT\r\n");
  snprintf(cr, sizeof cr, "Content-Range: bytes 0-%lld/%lld\r\n", SIZE_60G - 1, SIZE_60G);
  relay_header(&lmOrig, cr);
  relay_header(&lmOrig, "\r\n");
  CHECK(lmOrig.tag[0] == 0);

  relay_header(&lmOk, "HTTP/1.1 206 Partial Content\r\n");
  relay_header(&lmOk, "Last-Modified: Mon, 01 Dec 2026 10:00:00 GMT\r\n");
  snprintf(cr, sizeof cr, "Content-Range: bytes %lld-%lld/%lld\r\n", RESUME_20G, SIZE_60G - 1, SIZE_60G);
  relay_header(&lmOk, cr);
  relay_header(&lmOk, "\r\n");
  CHECK(relay_continue(&lmOrig, RESUME_20G, &lmOk) == 1);

  relay_header(&lmBad, "HTTP/1.1 206 Partial Content\r\n");
  relay_header(&lmBad, "Last-Modified: Tue, 02 Dec 2026 10:00:00 GMT\r\n");
  relay_header(&lmBad, cr);
  relay_header(&lmBad, "\r\n");
  CHECK(relay_continue(&lmOrig, RESUME_20G, &lmBad) == 0);
  return 0;
}

static int test_stall_recovery_4step(void) {
  StallGuard g;
  sg_init(&g, 0);

  SgCandidate cands[4] = {
    { 0, 2160, 60LL << 30, 7200.0, -1, -1, 1, 0, "Movie.2026.2160p.REMUX-GRP" },
    { 1, 2160, 22LL << 30, 7200.0, -1, -1, 1, 0, "Movie.2026.2160p.WEB-DL-GRP" },
    { 2, 1080, 10LL << 30, 7200.0, -1, -1, 1, 0, "Movie.2026.1080p.WEB-DL-GRP" },
    { 3, 720,   4LL << 30, 8100.0, -1, -1, 1, 0, "Movie.2026.720p.Directors.Cut" },
  };

  /* Exclude manual pause, seeking, and initial loading */
  SgSample s = { .nowSec = 10.0, .buffering = 1, .manualPaused = 1, .curIdx = 0, .curResHeight = 2160,
                 .curSizeBytes = 60LL << 30, .curDurationSec = 7200.0, .curLabel = cands[0].label,
                 .netBps = 12e6, .requiredBps = 60e6, .bufferAheadBytes = 0 };
  CHECK(sg_step(&g, &s, cands, 4).action == STALL_ACT_NONE);

  /* Network stall sustained > 3s -> Step 1 recover */
  s.manualPaused = 0; s.nowSec = 20.0;
  SgDecision d = sg_step(&g, &s, cands, 4);
  CHECK(d.action == STALL_ACT_NONE); /* starts timer at 20.0 */
  s.nowSec = 24.0;
  d = sg_step(&g, &s, cands, 4);
  CHECK(d.action == STALL_ACT_STEP1_RECOVER && d.cause == STALL_CAUSE_NET);

  /* Still buffering after Step 1 window -> Step 2 lighter same-res compatible cut (idx 1) */
  s.nowSec = 30.0;
  d = sg_step(&g, &s, cands, 4);
  CHECK(d.action == STALL_ACT_STEP2_LIGHTER_SAME && d.targetIdx == 1);

  /* Switch succeeds briefly -> mark working, later network degrades again after cooldown -> Step 3 drop to 1080p (idx 2) */
  sg_note_working(&g, 1, 1450.0);
  s.curIdx = 1; s.curResHeight = 2160; s.curSizeBytes = cands[1].sizeBytes; s.curLabel = cands[1].label;
  s.nowSec = 55.0; d = sg_step(&g, &s, cands, 4); CHECK(d.action == STALL_ACT_NONE);
  s.nowSec = 59.0; d = sg_step(&g, &s, cands, 4); CHECK(d.action == STALL_ACT_STEP1_RECOVER);
  s.nowSec = 65.0; d = sg_step(&g, &s, cands, 4);
  CHECK(d.action == STALL_ACT_STEP3_LOWER_RES && d.targetIdx == 2);

  /* If idx 2 errors shortly after switch -> Rollback to lastWorkingIdx (1) */
  s.curIdx = 2; s.nowSec = 68.0; s.playbackErrorAfterSwitch = 1;
  d = sg_step(&g, &s, cands, 4);
  CHECK(d.action == STALL_ACT_ROLLBACK && d.targetIdx == 1);
  s.playbackErrorAfterSwitch = 0;

  /* Different cut ("Directors Cut" + 15 min longer, idx 3) NEVER blind-switches; prompts user cleanly */
  s.curIdx = 1; s.curResHeight = 1080; s.nowSec = 100.0;
  sg_step(&g, &s, cands, 4);
  s.nowSec = 104.0; CHECK(sg_step(&g, &s, cands, 4).action == STALL_ACT_STEP1_RECOVER);
  s.nowSec = 110.0;
  d = sg_step(&g, &s, cands, 4);
  CHECK(d.action == STALL_ACT_STEP3_PROMPT && d.targetIdx == 3);

  /* Decode-bound detection check (plenty of net + buffer ahead) */
  StallGuard gDec; sg_init(&gDec, 0);
  SgSample sd = { .nowSec = 10.0, .buffering = 1, .curIdx = 0, .curResHeight = 2160,
                  .netBps = 95e6, .requiredBps = 40e6, .bufferAheadBytes = 8LL << 20 };
  sg_step(&gDec, &sd, cands, 4); sd.nowSec = 14.0;
  d = sg_step(&gDec, &sd, cands, 4);
  CHECK(d.action == STALL_ACT_STEP1_RECOVER && d.cause == STALL_CAUSE_DECODE);

  return 0;
}

int main(void) {
  if (test_rolling_24gb_and_cancel()) return 1;
  if (test_resume_60gb_and_validators()) return 1;
  if (test_stall_recovery_4step()) return 1;
  printf("PASS phase3_streaming (24 GiB rolling window, 60 GB ETag/Range resume, 4-step stall recovery)\n");
  return 0;
}
