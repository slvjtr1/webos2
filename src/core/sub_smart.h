/* Tier 2 (Silero VAD) & Tier 3 (language-safe Whisper Tiny ASR + multi-checkpoint FPS/cut solver).
   Never fakes verification; never compares spoken words in one language against subtitle text in another. */
#ifndef SB_SUB_SMART_H
#define SB_SUB_SMART_H
#include "core/sbasr.h"
#include "core/subs.h"
#include "core/voicesync.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  int    probs_count;
  int    seg_count;
  double speech_sec;
  double total_sec;
  float  speech_ratio;
  float  mean_prob;
  float  max_prob;
} SmartVadStats;

typedef struct {
  int    verified;       /* 1 only when confidence is strong AND checkpoints agree without a cut */
  int    cut_detected;   /* 1 when spaced checkpoints disagree non-linearly (> 1.8s residual across FPS ratios) */
  int    used_asr;       /* 1 if Whisper ASR alignment solved it */
  int    used_vad;       /* 1 if Silero VAD alignment solved it */
  int    lang_blocked;   /* 1 if direct ASR text match was skipped because audio_lang != sub_lang */
  int    matched_segs;   /* number of ASR/VAD anchors that matched */
  double shift;          /* seconds: t_film = t_sub * factor + shift */
  double factor;         /* frame-rate scale (e.g. 1.0, 25/23.976, 23.976/25, ...) */
  float  score;          /* confidence [0..1] */
  double max_residual;   /* seconds discrepancy between spaced checkpoints under best linear fit */
  char   reason[96];
} SmartAlignResult;

/* Discover & load libsbasr + MIT models from asset_dir/ultimate/models or exe_dir/overrides */
void smart_init(const char *asset_dir);
void smart_init_paths(const char *asset_dir, const char *exe_dir);
int  smart_asr_available(void);
int  smart_vad_available(void);
const sba_api *smart_sba_get(void);
void smart_release_models(void); /* frees cached VAD/ASR contexts on player close */

/* 1 = same language (direct ASR text alignment allowed),
   0 = known different languages (direct ASR text alignment FORBIDDEN),
  -1 = unknown/undetermined audio or subtitle language */
int smart_lang_compatible(const char *audio_lang, const char *sub_lang);

/* Tier 2: Silero VAD over 16 kHz mono float32 buffer; populates VoiceWindow (50 ms bins, 0..1) + stats */
int smart_vad_analyze(const float *pcm16k, int n_samples, double window_start_s,
                      VoiceWindow *out_win, sba_seg *out_segs, int max_segs, SmartVadStats *out_stats);

/* Tier 2 offset solver: matches Silero speech segments against subtitle cues over [-30, +30] s */
int smart_vad_match_cues(const sba_seg *vad_segs, int n_vad, double buf_start_s, double buf_dur_s,
                         const Cue *cues, int ncues, SmartAlignResult *out);

/* Tier 3: run Whisper ASR on one 16 kHz float32 speech window (already on media timeline window_start_s).
   lang_code: ISO-639-1 ("en", ...) or NULL/"auto". Respects cancel_flag. */
int smart_asr_transcribe_window(const char *lang_code, const float *pcm16k, int n_samples, double window_start_s,
                                sba_seg *out_segs, int max_segs, int max_threads, volatile int *cancel_flag);

/* Joint (factor, shift) solver over spaced ASR segments (t0/t1 on true film timeline) vs subtitle cues.
   Requires same-language match; enforces checkpoint consistency to detect scene cuts. */
int smart_solve_alignment(const sba_seg *asr_segs, int n_asr, const Cue *cues, int ncues, SmartAlignResult *out);

/* Safe dispatcher honoring language separation:
   - If smart_lang_compatible(audio_lang, sub_lang) == 1: aligns target cues directly against ASR segments.
   - If == 0 (e.g. English audio + Arabic sub): NEVER matches words across languages. Uses ref_cues (matching audio_lang)
     as a bridge if available; otherwise uses Tier 2 Silero VAD segments only when confident. */
int smart_align_safe(const char *audio_lang, const char *sub_lang,
                     const sba_seg *asr_segs, int n_asr,
                     const sba_seg *vad_segs, int n_vad, double buf_start_s, double buf_dur_s,
                     const Cue *target_cues, int n_target,
                     const Cue *ref_cues, int n_ref,
                     SmartAlignResult *out);

/* Audio PCM resampling helper: S16 interleaved -> 16 kHz mono float32 */
int smart_resample_s16_to_16k(const short *in_pcm, int in_frames, int in_rate, int in_ch,
                              float *out_16k, int max_out);

#ifdef __cplusplus
}
#endif
#endif
