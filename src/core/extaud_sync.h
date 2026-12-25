/* Cross-source audio synchronization math and clock-drift servo (pure, portable, host-testable).
   Aligns an external audio source to the currently playing video's timeline without assuming both files start at
   the same point. Handles fixed offsets (different intros, logos, recaps, cuts) within +-30 s, distinguishes fixed
   offsets from accumulating drift (PAL 25/23.976 speedup, clock skew), rejects low-confidence or ambiguous matches,
   and drives a smooth low-jitter playback-rate servo with rare soft re-seeks for large discontinuities. */
#ifndef SB_EXTAUD_SYNC_H
#define SB_EXTAUD_SYNC_H
#include <stdint.h>

#define EA_ENV_HZ        100     /* envelope feature rate (10 ms hop) */
#define EA_MAX_OFFSET_S  30.0    /* strict maximum initial alignment correction window (+-30 s) */
#define EA_MAX_DRIFT     0.06    /* maximum believable uniform drift ratio (~+-6%, covers PAL 4.27%) */
#define EA_MIN_DRIFT_ERR 0.04    /* minimum shift delta (s) across span to classify as drift vs fixed offset */
#define EA_MAX_CHAPS     64

/* Compact dual-feature acoustic envelope: log-RMS energy + positive onset flux. */
typedef struct {
  float *rms;
  float *onset;
  int n;
  int cap;
  double startSec;  /* presentation timestamp (s) of sample 0 */
  double prevRms;
  int hasPrev;
  /* streaming accumulator for converting arbitrary PCM sample rates into 10 ms hops */
  double accSq;
  int accCnt;
  int hopSamples;
  int sampleRate;
  double streamPts;
} EaEnv;

typedef enum {
  EA_SYNC_OK = 0,
  EA_SYNC_LOW_CONF = 1,
  EA_SYNC_OUT_OF_RANGE = 2,
  EA_SYNC_SILENCE = 3,
  EA_SYNC_BAD_INPUT = 4
} EaSyncStatus;

typedef enum {
  EA_ALIGN_NONE = 0,
  EA_ALIGN_AUDIO_NCC = 1,
  EA_ALIGN_CHAPTERS = 2,
  EA_ALIGN_MANUAL = 3
} EaAlignMethod;

typedef struct {
  EaSyncStatus status;
  EaAlignMethod method;
  double offsetSec;      /* ext_time = vid_time + offsetSec at anchorVidSec */
  double anchorVidSec;
  float score;           /* primary normalized correlation [0..1] (or chapter ratio) */
  float secondScore;     /* best competing peak >= 1.0 s away */
  float zScore;          /* (score - mean) / std across lag search */
  float confidence;      /* calibrated [0..1] confidence score */
} EaAlignResult;

typedef enum {
  EA_MODEL_FIXED = 0,
  EA_MODEL_DRIFT = 1,
  EA_MODEL_CUT_MISMATCH = 2
} EaModelKind;

typedef struct {
  double anchorVid;      /* video time (s) of reference anchor */
  double anchorExt;      /* mapped external audio time (s) at anchorVid */
  double driftRate;      /* d(ext)/d(vid) - 1.0; 0.0 for fixed offset */
  double manualOffset;   /* user fine-tuning offset (s), bounded to +-EA_MAX_OFFSET_S */
  float confidence;
  EaAlignMethod method;
  EaModelKind kind;
  int anchorCount;
} EaTimeline;

typedef struct {
  double vidSec;
  double offsetSec;
  float confidence;
} EaAnchor;

typedef struct {
  EaModelKind kind;
  double baseOffset;     /* refined offset at anchorA.vidSec */
  double driftRate;      /* 0.0 for fixed offset, non-zero for gradual drift */
  double deltaSec;       /* offsetB - offsetA */
} EaDriftResult;

typedef enum {
  EA_SERVO_HOLD = 0,     /* keep current rate (normal playback / deadband) */
  EA_SERVO_ADJUST = 1,   /* smoothly adjust playback rate to absorb drift */
  EA_SERVO_RESEEK = 2    /* large sustained discrepancy or user seek: soft re-seek */
} EaServoAction;

typedef struct {
  double errSmooth;      /* EMA-filtered (targetExt - playedExt) in seconds */
  int emaInit;
  double largeSince;     /* mono time when |errSmooth| first exceeded reseek threshold */
  double lastReseek;     /* mono time of last re-seek (cooldown) */
  double lastVidTime;
  int haveLastVid;
  double rateAdj;        /* multiplicative rate trim applied on top of (1 + driftRate), in [0.994, 1.006] */
  double integral;       /* tiny PI integral term to eliminate steady-state crystal offset */
} EaServo;

/* ---- Envelope builder ---- */
int  ea_env_init(EaEnv *e, int sampleRate, double startSec, int expectedSec);
void ea_env_free(EaEnv *e);
/* Feeds interleaved stereo int16 PCM into the 100 Hz envelope (downmixes L+R to mono). */
int  ea_env_feed_s16_stereo(EaEnv *e, const int16_t *pcm, int frames);
/* Feeds mono float PCM [-1..1] directly into the 100 Hz envelope (for unit tests / mono paths). */
int  ea_env_feed_f32_mono(EaEnv *e, const float *pcm, int frames);
int  ea_env_flush(EaEnv *e);

/* ---- Alignment ---- */
/* Aligns reference envelope (playing video) against external envelope (candidate audio).
   Returns EA_SYNC_OK only when peak lies within +-maxOffsetSec (capped to EA_MAX_OFFSET_S)
   and confidence gates pass. */
EaAlignResult ea_align_envelopes(const EaEnv *ref, const EaEnv *ext, double maxOffsetSec);

/* Narrow re-check alignment around an expected offset (e.g. +-searchHalfSec for drift verification). */
EaAlignResult ea_align_envelopes_near(const EaEnv *ref, const EaEnv *ext, double expectedOffsetSec, double searchHalfSec);

/* Fallback: chapter interval alignment when reference audio cannot be decoded (e.g. HLS/live). */
EaAlignResult ea_align_chapters(const double *vidChaps, int nVid, const double *extChaps, int nExt, double maxOffsetSec);

/* ---- Metadata FPS ratio hint ---- */
/* Returns 1 and fills *outDriftRate (= fpsVid / fpsExt - 1.0) only when fps metadata matches a
   standard film/TV ratio AND container durations confirm it within 0.3%. Otherwise returns 0. */
int ea_fps_ratio_hint(double fpsVid, double fpsExt, double durVid, double durExt, double *outDriftRate);

/* ---- Fixed offset vs accumulating drift ---- */
EaDriftResult ea_drift_analyze(const EaAnchor *a, const EaAnchor *b);
double ea_timeline_map(const EaTimeline *tl, double vidSec);
void   ea_timeline_apply_drift(EaTimeline *tl, const EaAnchor *a, const EaDriftResult *dr);

/* ---- Continuous clock-drift servo ---- */
void ea_servo_reset(EaServo *s, double nowSec);
EaServoAction ea_servo_update(EaServo *s, double nowSec, double dtSec, double vidSec, double targetExtSec,
                              double playedExtSec, int settling, double *outRateAdj);

/* ---- Helpers ---- */
const char *ea_sync_status_str(EaSyncStatus st);

#endif
