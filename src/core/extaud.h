/* Cross-source external audio playback & synchronization controller.
   Keeps the currently playing video pipeline untouched (video plane, HDR/DV, subtitles, seeking, resume) while
   streaming, synchronizing, and playing only the audio track from another available source via SDL2 audio
   (PulseAudio mixer on webOS, matching ui/sound.c). All calls are for the main thread; network I/O, demuxing,
   decoding, and synchronization run on background workers with deterministic cancellation and refcounted cleanup. */
#ifndef SB_EXTAUD_H
#define SB_EXTAUD_H
#include "core/stremio.h"
#include "core/video.h"
#include <stddef.h>

typedef enum {
  EA_IDLE = 0,
  EA_OPENING = 1,   /* connecting & inspecting external audio metadata/tracks */
  EA_SYNCING = 2,   /* aligning external audio to playing video timeline (+-30 s) */
  EA_ACTIVE = 3,    /* synchronized and playing smoothly (video pipeline muted) */
  EA_ERROR = 4      /* failed or uncertain sync; previous audio preserved/restored */
} ExtAudState;

typedef struct {
  int ord, channels, sampleRate, def;
  char lang[16], codec[16], title[64];
} ExtAudTrack;

/* Source info snapshot describing the currently playing video (used as alignment reference). */
typedef struct {
  const char *url;        /* playing video HTTP/local URL (unconverted original when available) */
  const char *hdrs;       /* optional addon request headers */
  const char *rhdrs;      /* optional addon response headers */
  const char *name;       /* human label for UI */
  const char *addon;
  double curTime;         /* current video position (s) */
  double duration;        /* 0 if unknown */
  double fps;             /* 0 if unknown */
  int isHls;              /* 1 if playing source is HLS/live */
  int isLive;             /* 1 if live broadcast */
  const double *chaps;    /* optional chapter start times (s) */
  int nchaps;
} ExtAudRef;

/* 1 when libsbdts exposes sbd_extaud_get (audio decoders available). */
int extaud_available(void);

/* Starts loading & synchronizing audio from `src` against `ref`.
   Cancels any in-flight preparation cleanly. While preparing, previous active audio (if any) keeps playing until
   the new source succeeds; on cancel or failure, previous audio is retained/restored. */
int extaud_start(const Stream *src, const ExtAudRef *ref);

/* Cancels any in-flight preparation without disturbing active audio (or stops active audio if none pending). */
void extaud_cancel(void);

/* Stops external audio completely and smoothly restores the video pipeline's built-in audio. */
void extaud_stop(int immediate);

/* Call once per frame from player_tick(). Drives transitions, crossfade, clock-drift servo, pause/seek tracking,
   and background drift verification. */
void extaud_tick(float dt, double vidTime, double vidDur, double vidFps, VidState vs, int settling, int vidLive,
                 const double *vidChaps, int nVidChaps);

ExtAudState extaud_state(void);
int         extaud_is_preparing(void);  /* 1 while EA_OPENING or EA_SYNCING */
int         extaud_is_active(void);     /* 1 while EA_ACTIVE */
const char *extaud_stage_text(void);    /* concise progress / status string */
const char *extaud_error_text(void);    /* concise error message when EA_ERROR */
const char *extaud_source_url(void);    /* active external source URL (or "" if none) */
const char *extaud_pending_url(void);   /* preparing external source URL (or "" if none) */
const char *extaud_source_name(void);   /* active external source display label */
const char *extaud_source_addon(void);  /* active external source addon name */

/* Track selection within the active external source. */
int extaud_tracks(ExtAudTrack *out, int max);
int extaud_current_track(void);
int extaud_select_track(int ord);

/* Active alignment & manual fine-tune offset (+-30 s). */
double extaud_offset(void);             /* total offset (auto + manual) in seconds */
double extaud_drift_pct(void);          /* detected drift rate in % (e.g. +4.27 or 0.0) */
float  extaud_confidence(void);         /* 0..1 alignment confidence */
double extaud_manual_offset(void);
void   extaud_set_manual_offset(double sec);

/* Concise status chip / info summary (e.g. "AC3 5.1 · +2.34 s") and Stats for nerds line. */
void extaud_summary(char *out, size_t cap);
int  extaud_nerd_line(char *out, size_t cap);

#endif
