/* Local VAD (Silero) and short-window ASR (Whisper) shared library interface (libsbasr.so).
   Loaded on demand; never crashes or blocks playback when absent.
   Exports a single C ABI table sba_get() with internal C++ symbols hidden. */
#ifndef SB_ASR_H
#define SB_ASR_H
#include <stddef.h>

#define SBA_API_VERSION 1
#define SBA_SAMPLE_RATE 16000
#define SBA_VAD_WINDOW  512    /* Silero v5/v6 window at 16 kHz = 32 ms */

typedef struct {
  double t0, t1;               /* seconds relative to the start of the buffer */
  float  no_speech;            /* Whisper no_speech_prob (0..1) or 0 for VAD */
  char   text[256];            /* UTF-8 recognized text (empty for pure VAD) */
} sba_seg;

typedef struct {
  int   (*api)(void);
  const char *(*version)(void);
  /* Silero VAD */
  void *(*vad_open)(const char *vad_model_path);
  /* Returns number of probability frames written (each frame = 512 samples = 32 ms), or < 0 on error */
  int   (*vad_probs)(void *vctx, const float *pcm16k, int n_samples, float *out_probs, int max_probs);
  /* Returns number of speech segments written (t0/t1 in seconds), or < 0 on error */
  int   (*vad_segments)(void *vctx, const float *pcm16k, int n_samples, sba_seg *out, int max_segs, float threshold);
  void  (*vad_close)(void *vctx);
  /* Whisper short-window ASR (runs only when CPU/RAM budget permits) */
  void *(*asr_open)(const char *asr_model_path);
  /* lang_code: spoken language ISO-639-1 ("en", "ar", ...) or NULL/"auto". Returns segments written, < 0 cancelled/err */
  int   (*asr_transcribe)(void *actx, const char *lang_code, const float *pcm16k, int n_samples,
                          sba_seg *out, int max_segs, int max_threads, volatile int *cancel_flag);
  void  (*asr_close)(void *actx);
} sba_api;

#endif
