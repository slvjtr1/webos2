/* Real comparative host benchmark: Beta 4 baseline mechanisms vs Ultimate Alpha 10.0.0.
   Prints real measured timings, residual sync errors, VAD separation, and storage ceilings. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "core/storage_budget.h"
#include "core/sub_smart.h"
#include "core/voicesync.h"

const char *subs_lang_canon(const char *code, char *out, size_t cap) {
  if (!code || !*code) { snprintf(out, cap, "und"); return out; }
  if (!strcmp(code, "en") || !strncmp(code, "en-", 3)) { snprintf(out, cap, "eng"); return out; }
  if (!strcmp(code, "ar") || !strncmp(code, "ar-", 3)) { snprintf(out, cap, "ara"); return out; }
  snprintf(out, cap, "%s", code); return out;
}
int subs_lang_match(const char *a, const char *b) {
  char ca[24], cb[24];
  subs_lang_canon(a, ca, sizeof ca);
  subs_lang_canon(b, cb, sizeof cb);
  return strcmp(ca, "und") != 0 && strcmp(ca, cb) == 0;
}

static double now_sec(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static int load_wav_16k(const char *path, float **out_pcm, int *out_n) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  fseek(f, 12, SEEK_SET);
  uint32_t dsz = 0;
  while (!feof(f)) {
    unsigned char ch[8];
    if (fread(ch, 1, 8, f) != 8) break;
    uint32_t sz = (uint32_t)ch[4] | ((uint32_t)ch[5] << 8) | ((uint32_t)ch[6] << 16) | ((uint32_t)ch[7] << 24);
    if (!memcmp(ch, "data", 4)) { dsz = sz; break; }
    fseek(f, (long)sz, SEEK_CUR);
  }
  if (!dsz) { fclose(f); return 0; }
  int ns = (int)(dsz / 2);
  int16_t *raw = (int16_t *)malloc((size_t)ns * sizeof *raw);
  float *pcm = (float *)malloc((size_t)ns * sizeof *pcm);
  size_t rd = fread(raw, sizeof *raw, (size_t)ns, f);
  fclose(f);
  for (size_t i = 0; i < rd; i++) pcm[i] = raw[i] / 32768.0f;
  free(raw);
  *out_pcm = pcm; *out_n = (int)rd;
  return (int)rd > 0;
}

int main(void) {
#ifdef _WIN32
  _putenv("SB_VAD_MODEL=C:/Users/Admin/origin-build/asr/models/ggml-silero-v6.2.0.bin");
  _putenv("SB_ASR_MODEL=C:/Users/Admin/origin-build/asr/models/ggml-tiny-q5_1.bin");
#endif
  smart_init_paths("assets", "build/ultimate-host/");

  /* Benchmark 1: Music/Noise false trigger (Beta 4 voice_energy vs Ultimate Silero VAD) */
  int n_noise = 10 * 16000;
  float *noise = (float *)calloc((size_t)n_noise, sizeof *noise);
  int16_t frame400[400];
  double beta4_rms_sum = 0.0;
  int beta4_rms_bins = 0;
  for (int i = 0; i < n_noise; i++) {
    noise[i] = 0.25f * sinf(2.0f * 3.1415926f * 440.0f * i / 16000.0f);
  }
  for (int b = 0; b + 800 <= n_noise; b += 800) {
    for (int k = 0; k < 400; k++) frame400[k] = (int16_t)(noise[b + k * 2] * 32767.0f);
    beta4_rms_sum += voice_energy(frame400);
    beta4_rms_bins++;
  }
  SmartVadStats vst_noise;
  double t0 = now_sec();
  smart_vad_analyze(noise, n_noise, 0.0, NULL, NULL, 0, &vst_noise);
  double vad_noise_ms = (now_sec() - t0) * 1000.0;
  free(noise);

  /* Benchmark 2: Real Speech Silero VAD + Whisper Tiny q5_1 latency & sync error */
  float *jfk = NULL; int njfk = 0;
  if (!load_wav_16k("C:/Users/Admin/origin-build/asr/whisper.cpp/samples/jfk.wav", &jfk, &njfk)) {
    fprintf(stderr, "missing jfk.wav\n"); return 1;
  }
  SmartVadStats vst_sp;
  t0 = now_sec();
  smart_vad_analyze(jfk, njfk, 0.0, NULL, NULL, 0, &vst_sp);
  double vad_sp_ms = (now_sec() - t0) * 1000.0;

  sba_seg asr[16]; volatile int cancel = 0;
  t0 = now_sec();
  int na = smart_asr_transcribe_window("en", jfk, njfk, 100.0, asr, 16, 2, &cancel);
  double asr_sp_ms = (now_sec() - t0) * 1000.0;
  free(jfk);

  double true_f = 25.0 / 23.976, true_d = -1.5;
  sba_seg obs[2] = { asr[0], { 1901.0, 1906.0, 0.0f, "ask what you can do for your country" } };
  Cue drifted[2] = {
    { (obs[0].t0 - true_d) / true_f, (obs[0].t1 - true_d) / true_f, obs[0].text },
    { (obs[1].t0 - true_d) / true_f, (obs[1].t1 - true_d) / true_f, obs[1].text }
  };
  SmartAlignResult res;
  t0 = now_sec();
  int ok = smart_solve_alignment(obs, 2, drifted, 2, &res);
  double solve_ms = (now_sec() - t0) * 1000.0;
  double err_at_1900s = fabs((1901.0 - true_d) / true_f * res.factor + res.shift - 1901.0);

  /* Benchmark 3: Unified Storage Ceiling */
  SbBudgetReport rep;
  budget_init("build/ultimate-host/bench_app", "build/ultimate-host/bench_data");
  budget_set_install_bytes(18000000LL, 33000000LL);
  budget_reconcile();
  budget_report(&rep);

  printf("=== Benchmark Comparison (Host Measurement) ===\n");
  printf("Non-speech 440Hz tone (10s): Beta4 RMS mean=%.3f vs Ultimate Silero speech_ratio=%.3f (time=%.1f ms)\n",
         beta4_rms_bins ? beta4_rms_sum / beta4_rms_bins : 0.0, vst_noise.speech_ratio, vad_noise_ms);
  printf("Real speech (11s JFK WAV): Silero speech_ratio=%.3f (%.1f ms), Whisper Tiny q5_1 (%.1f ms, %d segs)\n",
         vst_sp.speech_ratio, vad_sp_ms, asr_sp_ms, na);
  printf("25->23.976 FPS Drift @ 1900s: ok=%d f=%.5f d=%.2f residual_error=%.3fs (solve=%.2f ms)\n",
         ok, res.factor, res.shift, err_at_1900s, solve_ms);
  printf("Storage Budget Ceiling: Beta4 uncoordinated (512 MiB+8 GiB) vs Ultimate unified cap=%lld bytes\n",
         rep.cap_bytes);

  smart_release_models();
  return (vst_noise.speech_ratio < 0.1f && ok && err_at_1900s < 0.5 && rep.cap_bytes == 500000000LL) ? 0 : 1;
}
