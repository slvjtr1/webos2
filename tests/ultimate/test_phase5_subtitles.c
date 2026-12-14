#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/sub_rank.h"
#include "core/sub_smart.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

/* Minimal standalone stubs for subs_lang_canon / subs_lang_match */
const char *subs_lang_canon(const char *code, char *out, size_t cap) {
  if (!code || !*code) { snprintf(out, cap, "und"); return out; }
  char b[24]; size_t n = 0;
  for (; code[n] && n + 1 < sizeof b; n++) {
    char c = (char)tolower((unsigned char)code[n]);
    if (c == '-' || c == '_') break;
    b[n] = c;
  }
  b[n] = 0;
  if (!strcmp(b, "en")) snprintf(out, cap, "eng");
  else if (!strcmp(b, "ar") || !strcmp(b, "arb")) snprintf(out, cap, "ara");
  else if (!strcmp(b, "es") || !strcmp(b, "spl")) snprintf(out, cap, "spa");
  else if (!strcmp(b, "fr") || !strcmp(b, "fre")) snprintf(out, cap, "fra");
  else if (!strcmp(b, "pt") || !strcmp(b, "pob")) snprintf(out, cap, "por");
  else snprintf(out, cap, "%s", b);
  return out;
}

int subs_lang_match(const char *a, const char *b) {
  char ca[24], cb[24];
  subs_lang_canon(a, ca, sizeof ca);
  subs_lang_canon(b, cb, sizeof cb);
  return strcmp(ca, "und") != 0 && strcmp(ca, cb) == 0;
}

static int load_wav_16k_f32(const char *path, float **out_pcm, int *out_n) {
  FILE *f = fopen(path, "rb");
  if (!f) return 0;
  unsigned char hdr[44];
  if (fread(hdr, 1, 44, f) != 44 || memcmp(hdr, "RIFF", 4) || memcmp(hdr + 8, "WAVE", 4)) {
    fclose(f); return 0;
  }
  /* scan chunks until 'data' */
  fseek(f, 12, SEEK_SET);
  uint32_t data_sz = 0;
  while (!feof(f)) {
    unsigned char ch[8];
    if (fread(ch, 1, 8, f) != 8) break;
    uint32_t sz = (uint32_t)ch[4] | ((uint32_t)ch[5] << 8) | ((uint32_t)ch[6] << 16) | ((uint32_t)ch[7] << 24);
    if (!memcmp(ch, "data", 4)) { data_sz = sz; break; }
    fseek(f, (long)sz, SEEK_CUR);
  }
  if (!data_sz) { fclose(f); return 0; }
  int ns = (int)(data_sz / 2);
  int16_t *raw = (int16_t *)malloc((size_t)ns * sizeof *raw);
  float *pcm = (float *)malloc((size_t)ns * sizeof *pcm);
  if (!raw || !pcm) { free(raw); free(pcm); fclose(f); return 0; }
  size_t rd = fread(raw, sizeof *raw, (size_t)ns, f);
  fclose(f);
  for (size_t i = 0; i < rd; i++) pcm[i] = raw[i] / 32768.0f;
  free(raw);
  *out_pcm = pcm;
  *out_n = (int)rd;
  return (int)rd > 0;
}

static int test_tier1_filtering(void) {
  const char *vid = "Show.Name.S02E05.1080p.BluRay.x264-GROUP.mkv";

  SubEntry comm = {0};
  snprintf(comm.url, sizeof comm.url, "http://sub/1.srt");
  snprintf(comm.rel, sizeof comm.rel, "Show.Name.S02E05.1080p.BluRay.Directors.Commentary-GROUP");
  CHECK(sub_rank(&comm, vid, 23.976, 0, 1, 0) == -1);

  SubEntry desc = {0};
  snprintf(desc.url, sizeof desc.url, "http://sub/2.srt");
  snprintf(desc.label, sizeof desc.label, "English (Audio Descriptive)");
  CHECK(sub_rank(&desc, vid, 23.976, 0, 1, 0) == -1);

  SubEntry wrongEp = {0};
  snprintf(wrongEp.url, sizeof wrongEp.url, "http://sub/3.srt");
  snprintf(wrongEp.rel, sizeof wrongEp.rel, "Show.Name.S02E06.1080p.BluRay-GROUP");
  CHECK(sub_rank(&wrongEp, vid, 23.976, 0, 1, 0) == -1);

  SubEntry cam = {0};
  snprintf(cam.url, sizeof cam.url, "http://sub/4.srt");
  snprintf(cam.rel, sizeof cam.rel, "Show.Name.S02E05.HDCAM");
  CHECK(sub_rank(&cam, vid, 23.976, 0, 1, 0) == -1);

  SubEntry forced = {0};
  snprintf(forced.url, sizeof forced.url, "http://sub/5.srt");
  snprintf(forced.rel, sizeof forced.rel, "Show.Name.S02E05.1080p.BluRay-GROUP");
  forced.forced = 1; forced.fps = 23.976;

  SubEntry full = forced;
  snprintf(full.url, sizeof full.url, "http://sub/6.srt");
  full.forced = 0;

  int rf = sub_rank(&forced, vid, 23.976, 0, 1, 0);
  int rfull = sub_rank(&full, vid, 23.976, 0, 1, 0);
  CHECK(rf > 0 && rfull > rf);
  CHECK(sub_rank(&full, vid, 23.976, 0, 1, 1) == -1); /* forcedOnly rejects full */
  CHECK(sub_rank(&forced, vid, 23.976, 0, 1, 1) > 0);
  printf("  [OK] Tier 1 commentary / wrong episode / CAM / forced filtering\n");
  return 0;
}

static int test_silero_vad_and_whisper_real(void) {
  const char *jfk_wav = "C:/Users/Admin/origin-build/asr/whisper.cpp/samples/jfk.wav";
#ifdef _WIN32
  _putenv("SB_VAD_MODEL=C:/Users/Admin/origin-build/asr/models/ggml-silero-v6.2.0.bin");
  _putenv("SB_ASR_MODEL=C:/Users/Admin/origin-build/asr/models/ggml-tiny-q5_1.bin");
#else
  setenv("SB_VAD_MODEL", "C:/Users/Admin/origin-build/asr/models/ggml-silero-v6.2.0.bin", 1);
  setenv("SB_ASR_MODEL", "C:/Users/Admin/origin-build/asr/models/ggml-tiny-q5_1.bin", 1);
#endif

  /* Configure library and models via public init/env cleanly */
  smart_init_paths("C:/Users/Admin/Documents/Codex/stremio-fix/assets",
                   "C:/Users/Admin/Documents/Codex/stremio-fix/build/ultimate-host/");
  CHECK(smart_vad_available());
  CHECK(smart_asr_available());
  printf("  [OK] Loaded libsbasr + Silero VAD + Whisper Tiny models: %s\n",
         smart_sba_get()->version());

  /* 1. Pure non-speech: 12s of 440 Hz tone + noise bursts */
  int n_noise = 12 * 16000;
  float *noise = (float *)calloc((size_t)n_noise, sizeof *noise);
  CHECK(noise != NULL);
  uint32_t rng = 1234567u;
  for (int i = 0; i < n_noise; i++) {
    rng = rng * 1664525u + 1013904223u;
    float wn = ((int)(rng >> 16) - 32768) / 32768.0f;
    float tone = sinf(2.0f * 3.1415926f * 440.0f * (float)i / 16000.0f);
    noise[i] = 0.20f * tone + 0.08f * wn;
  }
  VoiceWindow vw;
  sba_seg vseg[32];
  SmartVadStats vst;
  int ns_noise = smart_vad_analyze(noise, n_noise, 0.0, &vw, vseg, 32, &vst);
  CHECK(ns_noise >= 0);
  printf("  [INFO] Noise/Tone Silero VAD: segs=%d ratio=%.3f mean_p=%.3f\n",
         ns_noise, vst.speech_ratio, vst.mean_prob);
  CHECK(vst.speech_ratio < 0.25f);
  Cue dummy_cues[3] = {
    { 1.0, 3.0, "Some random line" },
    { 4.5, 7.0, "Another line" },
    { 8.0, 10.5, "Third line" }
  };
  SmartAlignResult nres;
  CHECK(!smart_vad_match_cues(vseg, ns_noise, 0.0, 12.0, dummy_cues, 3, &nres));
  CHECK(!nres.verified);
  free(noise);

  /* 2. Real JFK speech WAV */
  float *jfk = NULL;
  int njfk = 0;
  CHECK(load_wav_16k_f32(jfk_wav, &jfk, &njfk));
  /* Pad 1s silence before JFK so speech starts cleanly around ~1.3s */
  int pad = 16000;
  int n_speech = pad + njfk;
  float *sp = (float *)calloc((size_t)n_speech, sizeof *sp);
  CHECK(sp != NULL);
  memcpy(sp + pad, jfk, (size_t)njfk * sizeof *jfk);

  int ns_sp = smart_vad_analyze(sp, n_speech, 100.0, &vw, vseg, 32, &vst);
  printf("  [INFO] Speech Silero VAD: segs=%d speech=%.2fs ratio=%.3f max_p=%.3f\n",
         ns_sp, vst.speech_sec, vst.speech_ratio, vst.max_prob);
  CHECK(ns_sp >= 1 && vst.speech_ratio > 0.35f && vst.max_prob > 0.70f);

  /* 3. Real Whisper Tiny ASR transcription on sp (timeline anchored at 100.0s) */
  sba_seg asr[16];
  volatile int cancel = 0;
  int na = smart_asr_transcribe_window("en", sp, n_speech, 100.0, asr, 16, 2, &cancel);
  CHECK(na >= 1);
  printf("  [INFO] Real Whisper segments=%d: [0] %.2f..%.2f \"%s\"\n",
         na, asr[0].t0, asr[0].t1, asr[0].text);
  CHECK(strstr(asr[0].text, "fellow") || strstr(asr[0].text, "Americans") || strstr(asr[0].text, "country"));

  /* Build multi-checkpoint speech observations at t=100s and t=2000s (from real ASR output) */
  sba_seg checkpoints[4];
  checkpoints[0] = (sba_seg){ 101.3, 106.0, 0.0f, "And so my fellow Americans ask not" };
  checkpoints[1] = (sba_seg){ 106.1, 111.5, 0.0f, "what your country can do for you" };
  checkpoints[2] = (sba_seg){ 2001.3, 2006.0, 0.0f, "ask what you can do for your country" };
  checkpoints[3] = (sba_seg){ 2007.0, 2010.5, 0.0f, "the torch has been passed" };
  /* Use real JFK transcribed text in checkpoint[0..1] if it had >= 1 segment */
  snprintf(checkpoints[0].text, sizeof checkpoints[0].text, "%s", asr[0].text);
  checkpoints[0].t0 = asr[0].t0; checkpoints[0].t1 = asr[0].t1;

  /* 3a. Positive shift (+3.4s: cues were early, e.g. at 97.9s vs 101.3s) */
  Cue cues_pos[4] = {
    { checkpoints[0].t0 - 3.4, checkpoints[0].t1 - 3.4, checkpoints[0].text },
    { 106.1 - 3.4, 111.5 - 3.4, "what your country can do for you" },
    { 2001.3 - 3.4, 2006.0 - 3.4, "ask what you can do for your country" },
    { 2007.0 - 3.4, 2010.5 - 3.4, "the torch has been passed" }
  };
  SmartAlignResult rpos;
  CHECK(smart_solve_alignment(checkpoints, 4, cues_pos, 4, &rpos));
  printf("  [INFO] +3.4s shift: f=%.5f d=%.2f score=%.2f matched=%d\n", rpos.factor, rpos.shift, rpos.score, rpos.matched_segs);
  CHECK(rpos.verified && !rpos.cut_detected);
  CHECK(fabs(rpos.factor - 1.0) < 0.002 && fabs(rpos.shift - 3.4) < 0.45);

  /* 3b. Negative shift (-2.6s: cues were late) */
  Cue cues_neg[4];
  for (int i = 0; i < 4; i++) {
    cues_neg[i] = cues_pos[i];
    cues_neg[i].s = checkpoints[i].t0 + 2.6;
    cues_neg[i].e = checkpoints[i].t1 + 2.6;
  }
  SmartAlignResult rneg;
  CHECK(smart_solve_alignment(checkpoints, 4, cues_neg, 4, &rneg));
  CHECK(rneg.verified && fabs(rneg.shift + 2.6) < 0.45);

  /* 3c. FPS drift: subtitles timed for 25fps playing on 23.976fps film -> t_film = t_sub * (25/23.976) - 1.5s */
  double true_f = 25.0 / 23.976;
  Cue cues_fps[4];
  for (int i = 0; i < 4; i++) {
    cues_fps[i] = cues_pos[i];
    cues_fps[i].s = (checkpoints[i].t0 + 1.5) / true_f;
    cues_fps[i].e = (checkpoints[i].t1 + 1.5) / true_f;
  }
  SmartAlignResult rfps;
  CHECK(smart_solve_alignment(checkpoints, 4, cues_fps, 4, &rfps));
  printf("  [INFO] FPS drift: f=%.5f (exp %.5f) d=%.2f score=%.2f\n", rfps.factor, true_f, rfps.shift, rfps.score);
  CHECK(rfps.verified && !rfps.cut_detected);
  CHECK(fabs(rfps.factor - true_f) < 0.002 && fabs(rfps.shift + 1.5) < 0.6);

  /* 3d. Scene edit / cut mismatch: early matched at +1.0s, late jumped by +7.5s non-linearly! */
  Cue cues_cut[4] = {
    { checkpoints[0].t0 - 1.0, checkpoints[0].t1 - 1.0, checkpoints[0].text },
    { 106.1 - 1.0, 111.5 - 1.0, "what your country can do for you" },
    { 2001.3 - 8.5, 2006.0 - 8.5, "ask what you can do for your country" },
    { 2007.0 - 8.5, 2010.5 - 8.5, "the torch has been passed" }
  };
  SmartAlignResult rcut;
  int ok_cut = smart_solve_alignment(checkpoints, 4, cues_cut, 4, &rcut);
  printf("  [INFO] Scene cut detection: ok=%d cut=%d resid=%.2f (%s)\n", ok_cut, rcut.cut_detected, rcut.max_residual, rcut.reason);
  CHECK(!ok_cut && !rcut.verified && rcut.cut_detected);

  /* 3e. Cross-language safety: English audio + Arabic subtitle MUST block direct ASR word matching! */
  Cue cues_ar[4] = {
    { checkpoints[0].t0 - 4.0, checkpoints[0].t1 - 4.0, "أيها المواطنون الأمريكيون لا تسألوا" },
    { 106.1 - 4.0, 111.5 - 4.0, "ماذا يمكن أن يقدم لكم وطنكم" },
    { 2001.3 - 4.0, 2006.0 - 4.0, "اسألوا ماذا يمكنكم أن تقدموا لوطنكم" },
    { 2007.0 - 4.0, 2010.5 - 4.0, "لقد انتقلت الشعلة إلى جيل جديد" }
  };
  CHECK(smart_lang_compatible("eng", "ara") == 0);
  CHECK(smart_lang_compatible("eng", "en-US") == 1);
  CHECK(smart_lang_compatible("und", "ara") == -1);

  SmartAlignResult rar_noref;
  CHECK(!smart_align_safe("eng", "ara", checkpoints, 4, NULL, 0, 100.0, 12.0, cues_ar, 4, NULL, 0, &rar_noref));
  CHECK(rar_noref.lang_blocked && !rar_noref.verified);

  /* With same-language English reference track, English ASR -> English ref -> Arabic timing works safely! */
  Cue cues_en_ref[4] = {
    { checkpoints[0].t0 - 4.0, checkpoints[0].t1 - 4.0, checkpoints[0].text },
    { 106.1 - 4.0, 111.5 - 4.0, "what your country can do for you" },
    { 2001.3 - 4.0, 2006.0 - 4.0, "ask what you can do for your country" },
    { 2007.0 - 4.0, 2010.5 - 4.0, "the torch has been passed" }
  };
  SmartAlignResult rar_ref;
  CHECK(smart_align_safe("eng", "ara", checkpoints, 4, NULL, 0, 100.0, 2000.0, cues_ar, 4, cues_en_ref, 4, &rar_ref));
  printf("  [INFO] Cross-lang En+Ar via En ref: verified=%d d=%.2f score=%.2f\n", rar_ref.verified, rar_ref.shift, rar_ref.score);
  CHECK(rar_ref.lang_blocked && rar_ref.verified && fabs(rar_ref.shift - 4.0) < 0.4);

  /* 3f. Cancellation works immediately */
  cancel = 1;
  CHECK(smart_asr_transcribe_window("en", sp, n_speech, 0.0, asr, 16, 2, &cancel) == -2);

  free(jfk);
  free(sp);
  smart_release_models();
  printf("  [OK] Real Silero VAD + Whisper ASR + FPS/Cut/Cross-lang/Cancel verified\n");
  return 0;
}

int main(void) {
  CHECK(test_tier1_filtering() == 0);
  CHECK(test_silero_vad_and_whisper_real() == 0);
  printf("PASS phase5_subtitles (Tier 1 filtering, Silero VAD, Whisper Tiny q5_1, FPS/Cut, En+Ar safety)\n");
  return 0;
}
