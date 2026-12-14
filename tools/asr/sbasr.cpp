#include "core/sbasr.h"
#include "whisper.h"
#include "ggml.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define SBA_API extern "C" __declspec(dllexport)
#else
#define SBA_API extern "C" __attribute__((visibility("default")))
#endif

static void quiet_log(enum ggml_log_level level, const char *text, void *user_data) {
  (void)level; (void)text; (void)user_data;
}

static void init_logs_once(void) {
  static int done = 0;
  if (done) return;
  done = 1;
  if (!std::getenv("SB_ASR_LOG")) {
    ggml_log_set(quiet_log, nullptr);
    whisper_log_set(quiet_log, nullptr);
  }
}

static int sba_api_v(void) { return SBA_API_VERSION; }

static const char *sba_ver(void) {
  static char v[96];
  std::snprintf(v, sizeof v, "whisper.cpp %s (silero-vad + whisper-asr)", whisper_version());
  return v;
}

static void *sba_vad_open(const char *model_path) {
  if (!model_path || !*model_path) return nullptr;
  init_logs_once();
  struct whisper_vad_context_params cp = whisper_vad_default_context_params();
  cp.n_threads = 1;
  cp.use_gpu = false;
  return whisper_vad_init_from_file_with_params(model_path, cp);
}

static int sba_vad_probs(void *vh, const float *pcm16k, int n_samples, float *out_probs, int max_probs) {
  struct whisper_vad_context *vctx = (struct whisper_vad_context *)vh;
  if (!vctx || !pcm16k || n_samples <= 0 || !out_probs || max_probs <= 0) return -1;
  if (!whisper_vad_detect_speech(vctx, pcm16k, n_samples)) return -1;
  int n = whisper_vad_n_probs(vctx);
  float *p = whisper_vad_probs(vctx);
  if (!p || n <= 0) return 0;
  int k = n < max_probs ? n : max_probs;
  std::memcpy(out_probs, p, (size_t)k * sizeof(float));
  return k;
}

static int sba_vad_segments(void *vh, const float *pcm16k, int n_samples, sba_seg *out, int max_segs, float threshold) {
  struct whisper_vad_context *vctx = (struct whisper_vad_context *)vh;
  if (!vctx || !pcm16k || n_samples <= 0 || !out || max_segs <= 0) return -1;
  struct whisper_vad_params vp = whisper_vad_default_params();
  if (threshold > 0.05f && threshold < 0.95f) vp.threshold = threshold;
  vp.min_speech_duration_ms = 200;
  vp.min_silence_duration_ms = 120;
  vp.speech_pad_ms = 30;
  struct whisper_vad_segments *segs = whisper_vad_segments_from_samples(vctx, vp, pcm16k, n_samples);
  if (!segs) return -1;
  int n = whisper_vad_segments_n_segments(segs);
  int k = 0;
  for (int i = 0; i < n && k < max_segs; i++) {
    /* whisper_vad_segments_get_segment_t0/t1 return centiseconds (samples_to_cs) */
    out[k].t0 = whisper_vad_segments_get_segment_t0(segs, i) / 100.0;
    out[k].t1 = whisper_vad_segments_get_segment_t1(segs, i) / 100.0;
    out[k].no_speech = 0.0f;
    out[k].text[0] = 0;
    k++;
  }
  whisper_vad_free_segments(segs);
  return k;
}

static void sba_vad_close(void *vh) {
  if (vh) whisper_vad_free((struct whisper_vad_context *)vh);
}

static void *sba_asr_open(const char *model_path) {
  if (!model_path || !*model_path) return nullptr;
  init_logs_once();
  struct whisper_context_params cp = whisper_context_default_params();
  cp.use_gpu = false;
  cp.flash_attn = false;
  return whisper_init_from_file_with_params(model_path, cp);
}

static bool sba_abort_cb(void *ud) {
  volatile int *c = (volatile int *)ud;
  return c && *c != 0;
}

static int sba_asr_transcribe(void *ah, const char *lang_code, const float *pcm16k, int n_samples,
                              sba_seg *out, int max_segs, int max_threads, volatile int *cancel_flag) {
  struct whisper_context *ctx = (struct whisper_context *)ah;
  if (!ctx || !pcm16k || n_samples <= 0 || !out || max_segs <= 0) return -1;
  if (cancel_flag && *cancel_flag) return -2;

  struct whisper_full_params fp = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
  fp.n_threads = max_threads > 0 ? (max_threads > 2 ? 2 : max_threads) : 1;
  fp.translate = false;
  fp.no_timestamps = false;
  fp.no_context = true;
  fp.single_segment = false;
  fp.print_special = false;
  fp.print_progress = false;
  fp.print_realtime = false;
  fp.print_timestamps = false;
  fp.suppress_blank = true;
  fp.suppress_nst = true;
  fp.temperature = 0.0f;
  fp.temperature_inc = 0.0f; /* avoid slow multi-temperature fallback retries on low-end TVs */
  fp.greedy.best_of = 1;
  fp.language = (lang_code && *lang_code) ? lang_code : "auto";
  fp.detect_language = false;
  fp.abort_callback = sba_abort_cb;
  fp.abort_callback_user_data = (void *)cancel_flag;

  if (whisper_full(ctx, fp, pcm16k, n_samples) != 0) {
    return (cancel_flag && *cancel_flag) ? -2 : -1;
  }
  if (cancel_flag && *cancel_flag) return -2;

  int n = whisper_full_n_segments(ctx);
  int k = 0;
  for (int i = 0; i < n && k < max_segs; i++) {
    const char *txt = whisper_full_get_segment_text(ctx, i);
    if (!txt) continue;
    while (*txt == ' ' || *txt == '\t') txt++;
    if (!*txt) continue;
    out[k].t0 = whisper_full_get_segment_t0(ctx, i) / 100.0;
    out[k].t1 = whisper_full_get_segment_t1(ctx, i) / 100.0;
    out[k].no_speech = whisper_full_get_segment_no_speech_prob(ctx, i);
    std::snprintf(out[k].text, sizeof out[k].text, "%s", txt);
    k++;
  }
  return k;
}

static void sba_asr_close(void *ah) {
  if (ah) whisper_free((struct whisper_context *)ah);
}

static const sba_api SBA_ = {
  sba_api_v,
  sba_ver,
  sba_vad_open,
  sba_vad_probs,
  sba_vad_segments,
  sba_vad_close,
  sba_asr_open,
  sba_asr_transcribe,
  sba_asr_close
};

SBA_API const sba_api *sba_get(void) { return &SBA_; }
