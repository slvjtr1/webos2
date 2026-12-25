/* Focused unit tests for Cross-Source Audio synchronization math, drift analysis,
   chapter fallback, FPS ratio detection, and continuous clock-drift servo. */
#include "core/extaud_sync.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static int g_pass = 0, g_fail = 0;

#define CHECK(cond, msg) do { \
  if (cond) { g_pass++; } \
  else { g_fail++; fprintf(stderr, "FAIL [%d]: %s\n", __LINE__, msg); } \
} while (0)

/* Deterministic pseudo-random generator for reproducible synthetic audio streams. */
static uint32_t rng_next(uint32_t *st) {
  uint32_t x = *st;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  *st = x;
  return x;
}

/* Generates a rich film-like synthetic audio envelope (sparse dialogue bursts + effects + pauses). */
static void make_film_pcm(float *out, int frames, int sr, uint32_t seed, float gain) {
  uint32_t st = seed ? seed : 0x12345678u;
  int i = 0;
  while (i < frames) {
    int isBurst = (rng_next(&st) % 100) < 55;
    int durMs = isBurst ? (120 + (int)(rng_next(&st) % 900)) : (250 + (int)(rng_next(&st) % 1400));
    int len = durMs * (sr / 1000);
    if (i + len > frames) len = frames - i;
    float amp = isBurst ? (0.15f + 0.65f * ((rng_next(&st) % 1000) / 1000.0f)) : 0.008f;
    float freq = 180.0f + (rng_next(&st) % 600);
    for (int k = 0; k < len; k++) {
      /* Fast attack, smooth decay inside each burst to emulate real dialogue/effects. */
      float env = isBurst ? (k < 200 ? k / 200.0f : (len - k < 300 ? (len - k) / 300.0f : 1.0f)) : 1.0f;
      float noise = ((float)(rng_next(&st) & 0xFFFF) / 32768.0f - 1.0f) * 0.25f;
      float tone = sinf(6.2831853f * freq * (float)k / (float)sr);
      out[i + k] = (tone * 0.75f + noise) * amp * env * gain;
    }
    i += len;
  }
}

static void build_env(EaEnv *e, const float *pcm, int startFr, int nFr, int sr, double startSec) {
  ea_env_init(e, sr, startSec, nFr / sr + 2);
  ea_env_feed_f32_mono(e, pcm + startFr, nFr);
  ea_env_flush(e);
}

static void test_alignment_cases(void) {
  const int sr = 8000;
  const int totalSec = 180;
  const int totalFr = totalSec * sr;
  float *master = malloc((size_t)totalFr * sizeof(float));
  float *noise = malloc((size_t)totalFr * sizeof(float));
  make_film_pcm(master, totalFr, sr, 0xCAFEBABEu, 1.0f);
  make_film_pcm(noise, totalFr, sr, 0xDEADBEEFu, 1.0f);

  /* 1. Zero offset */
  {
    EaEnv ref, ext;
    build_env(&ref, master, 60 * sr, 22 * sr, sr, 60.0);
    build_env(&ext, master, 28 * sr, 86 * sr, sr, 28.0);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "zero offset status ok");
    CHECK(fabs(r.offsetSec) < 0.02, "zero offset error < 20 ms");
    CHECK(r.confidence > 0.7f, "zero offset high confidence");
    ea_env_free(&ref); ea_env_free(&ext);
  }

  /* 2. Positive offset (+7.45 s): ext_time = vid_time + 7.45 */
  {
    double trueOff = 7.45;
    EaEnv ref, ext;
    build_env(&ref, master, 60 * sr, 22 * sr, sr, 60.0);
    /* Shift external container timestamps by -trueOff relative to master content: content at t_m lives at t_ext = t_m + trueOff. */
    build_env(&ext, master, 28 * sr, 86 * sr, sr, 28.0 + trueOff);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "+7.45 s offset status ok");
    CHECK(fabs(r.offsetSec - trueOff) < 0.025, "+7.45 s offset error < 25 ms");
    ea_env_free(&ref); ea_env_free(&ext);
  }

  /* 3. Negative offset (-18.20 s) */
  {
    double trueOff = -18.20;
    EaEnv ref, ext;
    build_env(&ref, master, 80 * sr, 22 * sr, sr, 80.0);
    build_env(&ext, master, 48 * sr, 86 * sr, sr, 48.0 + trueOff);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "-18.20 s offset status ok");
    CHECK(fabs(r.offsetSec - trueOff) < 0.025, "-18.20 s offset error < 25 ms");
    ea_env_free(&ref); ea_env_free(&ext);
  }

  /* 4. Different intro/recap length (+24.5 s shift) */
  {
    double trueOff = 24.5;
    EaEnv ref, ext;
    build_env(&ref, master, 70 * sr, 22 * sr, sr, 70.0);
    build_env(&ext, master, 38 * sr, 86 * sr, sr, 38.0 + trueOff);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "+24.5 s intro shift status ok");
    CHECK(fabs(r.offsetSec - trueOff) < 0.025, "+24.5 s intro shift error < 25 ms");
    ea_env_free(&ref); ea_env_free(&ext);
  }

  /* 5. Gain invariance (-24 dB quieter external source) */
  {
    double trueOff = -5.30;
    float *quiet = malloc((size_t)totalFr * sizeof(float));
    for (int i = 0; i < totalFr; i++) quiet[i] = master[i] * 0.063f; /* ~-24 dB */
    EaEnv ref, ext;
    build_env(&ref, master, 60 * sr, 22 * sr, sr, 60.0);
    build_env(&ext, quiet, 28 * sr, 86 * sr, sr, 28.0 + trueOff);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "-24 dB gain invariance status ok");
    CHECK(fabs(r.offsetSec - trueOff) < 0.03, "-24 dB gain invariance error < 30 ms");
    ea_env_free(&ref); ea_env_free(&ext);
    free(quiet);
  }

  /* 6. Out-of-range offset (+42.0 s) must NOT silently succeed */
  {
    double trueOff = 42.0;
    EaEnv ref, ext;
    build_env(&ref, master, 80 * sr, 22 * sr, sr, 80.0);
    build_env(&ext, master, 48 * sr, 86 * sr, sr, 48.0 + trueOff);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status != EA_SYNC_OK, "+42.0 s offset rejected");
    ea_env_free(&ref); ea_env_free(&ext);
  }

  /* 7. Silence rejected */
  {
    float *sil = calloc((size_t)(30 * sr), sizeof(float));
    EaEnv ref, ext;
    build_env(&ref, sil, 0, 22 * sr, sr, 0.0);
    build_env(&ext, master, 0, 30 * sr, sr, 0.0);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_SILENCE, "silence rejected as EA_SYNC_SILENCE");
    ea_env_free(&ref); ea_env_free(&ext);
    free(sil);
  }

  /* 8. Completely unrelated audio rejected as low confidence */
  {
    EaEnv ref, ext;
    build_env(&ref, master, 60 * sr, 22 * sr, sr, 60.0);
    build_env(&ext, noise, 28 * sr, 86 * sr, sr, 28.0);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status != EA_SYNC_OK, "unrelated audio rejected");
    ea_env_free(&ref); ea_env_free(&ext);
  }

  /* 9. Ambiguous repetitive periodic signal rejected */
  {
    int n = 90 * sr;
    float *rep = calloc((size_t)n, sizeof(float));
    for (int i = 0; i < n; i++) {
      int mod = i % (4 * sr);
      if (mod < sr / 2) rep[i] = 0.6f * sinf(6.2831853f * 440.0f * (float)i / (float)sr);
    }
    EaEnv ref, ext;
    build_env(&ref, rep, 30 * sr, 22 * sr, sr, 30.0);
    build_env(&ext, rep, 0, 86 * sr, sr, 0.0);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_LOW_CONF, "ambiguous periodic signal rejected");
    ea_env_free(&ref); ea_env_free(&ext);
    free(rep);
  }

  /* 10. Stereo int16 feed helper */
  {
    int n = 25 * sr;
    int16_t *st = malloc((size_t)n * 2 * sizeof(int16_t));
    for (int i = 0; i < n; i++) {
      int16_t v = (int16_t)(master[40 * sr + i] * 28000.0f);
      st[2 * i] = v; st[2 * i + 1] = v;
    }
    EaEnv ref, ext;
    ea_env_init(&ref, sr, 40.0, 26);
    ea_env_feed_s16_stereo(&ref, st, n);
    ea_env_flush(&ref);
    build_env(&ext, master, 20 * sr, 70 * sr, sr, 20.0 + 3.25);
    EaAlignResult r = ea_align_envelopes(&ref, &ext, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "stereo s16 feed ok");
    CHECK(fabs(r.offsetSec - 3.25) < 0.03, "stereo s16 offset error < 30 ms");
    ea_env_free(&ref); ea_env_free(&ext);
    free(st);
  }

  free(master);
  free(noise);
}

static void test_drift_and_fps(void) {
  /* Fixed offset: +5.00 s then +5.01 s over 120 s */
  {
    EaAnchor a = { 100.0, 5.00, 0.85f };
    EaAnchor b = { 220.0, 5.01, 0.90f };
    EaDriftResult dr = ea_drift_analyze(&a, &b);
    CHECK(dr.kind == EA_MODEL_FIXED, "small delta classified as fixed offset");
    CHECK(dr.driftRate == 0.0, "fixed offset driftRate is 0");
    CHECK(fabs(dr.baseOffset - 5.005) < 0.01, "weighted average offset");
  }

  /* Gradual PAL drift: 25/23.976 - 1 ~= +0.042709 */
  {
    double trueRate = 25.0 / 23.976023976 - 1.0;
    EaAnchor a = { 100.0, 2.00, 0.9f };
    EaAnchor b = { 300.0, 2.00 + 200.0 * trueRate, 0.9f };
    EaDriftResult dr = ea_drift_analyze(&a, &b);
    CHECK(dr.kind == EA_MODEL_DRIFT, "PAL speedup classified as drift");
    CHECK(fabs(dr.driftRate - trueRate) < 0.0005, "drift rate estimated accurately");

    EaTimeline tl = { 0 };
    ea_timeline_apply_drift(&tl, &a, &dr);
    double mapped = ea_timeline_map(&tl, 700.0);
    double expected = 102.0 + 600.0 * (1.0 + trueRate);
    CHECK(fabs(mapped - expected) < 0.35, "timeline maps 10 min ahead accurately");
  }

  /* Structural cut mismatch (+5.0 s -> +18.0 s across 60 s = +21.7% slope) */
  {
    EaAnchor a = { 100.0, 5.0, 0.9f };
    EaAnchor b = { 160.0, 18.0, 0.9f };
    EaDriftResult dr = ea_drift_analyze(&a, &b);
    CHECK(dr.kind == EA_MODEL_CUT_MISMATCH, "large abrupt shift flagged as cut mismatch");
  }

  /* FPS ratio hint corroborated by duration */
  {
    double rate = 0;
    double dVid = 6000.0;
    double dExt = dVid * (25.0 / 23.976023976);
    CHECK(ea_fps_ratio_hint(25.0, 23.976, dVid, dExt, &rate) == 1, "PAL FPS hint accepted when duration agrees");
    CHECK(fabs(rate - (25.0 / 23.976023976 - 1.0)) < 0.001, "PAL FPS hint rate matches");
    CHECK(ea_fps_ratio_hint(25.0, 23.976, dVid, dVid, &rate) == 0, "PAL FPS hint rejected when duration disagrees");
    CHECK(ea_fps_ratio_hint(23.976, 23.976, dVid, dVid, &rate) == 0, "identical FPS produces no hint");
  }
}

static void test_chapters_and_servo(void) {
  /* Chapter alignment with +12.3 s offset */
  {
    double vid[5] = { 0.0, 120.0, 540.0, 1180.0, 1900.0 };
    double ext[5] = { 0.0, 132.3, 552.3, 1192.3, 1912.3 };
    EaAlignResult r = ea_align_chapters(vid, 5, ext, 5, EA_MAX_OFFSET_S);
    CHECK(r.status == EA_SYNC_OK, "chapter align ok");
    CHECK(fabs(r.offsetSec - 12.3) < 0.1, "chapter align offset accurate");
  }

  /* Chapter alignment out of range (+45 s) rejected */
  {
    double vid[5] = { 0.0, 120.0, 540.0, 1180.0, 1900.0 };
    double ext[5] = { 0.0, 165.0, 585.0, 1225.0, 1945.0 };
    EaAlignResult r = ea_align_chapters(vid, 5, ext, 5, EA_MAX_OFFSET_S);
    CHECK(r.status != EA_SYNC_OK, "chapter align > 30 s rejected");
  }

  /* Servo deadband resists jitter */
  {
    EaServo s; ea_servo_reset(&s, 0.0);
    double rate = 1.0;
    for (int i = 0; i < 60; i++) {
      double t = i * 0.1;
      double jitter = (i % 2 == 0) ? 0.08 : -0.08;
      EaServoAction a = ea_servo_update(&s, t, 0.1, 100.0 + t, 100.0 + t + jitter, 100.0 + t, 0, &rate);
      CHECK(a != EA_SERVO_RESEEK, "jitter never triggers reseek");
      CHECK(fabs(rate - 1.0) < 0.001, "jitter stays inside deadband");
    }
  }

  /* Servo gentle trim absorbs +150 ms drift */
  {
    EaServo s; ea_servo_reset(&s, 0.0);
    double rate = 1.0;
    EaServoAction last = EA_SERVO_HOLD;
    for (int i = 0; i < 40; i++) {
      double t = i * 0.2;
      last = ea_servo_update(&s, t, 0.2, 100.0 + t, 100.15 + t, 100.0 + t, 0, &rate);
    }
    CHECK(last == EA_SERVO_ADJUST, "sustained +150 ms triggers gentle rate adjust");
    CHECK(rate > 1.0005 && rate <= 1.0061, "rate adjust bounded to +0.6%");
  }

  /* Servo sustained large drift triggers soft reseek with cooldown (over 10 s -> at most 3 with 4 s cooldown) */
  {
    EaServo s; ea_servo_reset(&s, 0.0);
    double rate = 1.0;
    int reseekCount = 0;
    double lastAt = -100.0;
    for (int i = 0; i < 40; i++) {
      double t = 5.0 + i * 0.25;
      EaServoAction a = ea_servo_update(&s, t, 0.25, 100.0 + i * 0.25, 101.2 + i * 0.25, 100.0 + i * 0.25, 0, &rate);
      if (a == EA_SERVO_RESEEK) {
        CHECK(t - lastAt >= 3.99, "reseek respects 4 s cooldown");
        lastAt = t;
        reseekCount++;
      }
    }
    CHECK(reseekCount >= 2 && reseekCount <= 3, "sustained large error reseeks with cooldown");
  }

  /* User seek jump triggers immediate reseek */
  {
    EaServo s; ea_servo_reset(&s, 10.0);
    double rate = 1.0;
    ea_servo_update(&s, 10.0, 0.1, 100.0, 100.0, 100.0, 0, &rate);
    EaServoAction a = ea_servo_update(&s, 10.1, 0.1, 250.0, 250.0, 100.0, 0, &rate);
    CHECK(a == EA_SERVO_RESEEK, "user seek jump triggers immediate reseek");
  }
}

int main(void) {
  test_alignment_cases();
  test_drift_and_fps();
  test_chapters_and_servo();
  printf("extaud_sync tests: %d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
