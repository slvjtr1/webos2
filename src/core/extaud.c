#include "core/extaud.h"
#include "core/extaud_sync.h"
#include "core/hproxy.h"
#include "core/i18n.h"
#include "core/net.h"
#include "core/sbdts.h"
#include "platform/plat.h"
#include <SDL2/SDL.h>
#include <ctype.h>
#include <dlfcn.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#define EA_RATE          48000
#define EA_CH            2
#define EA_RING_FRAMES   (EA_RATE * 4)     /* 4 s stereo s16 ring (~768 KB) */
#define EA_PREFILL_FR    (EA_RATE * 3 / 5) /* 0.6 s prefill before switching */
#define EA_RD_CACHE      (64 << 10)        /* compact 64 KiB read-ahead (no multi-MiB blind video download) */
#define EA_SYNC_REF_SEC  22                /* reference audio window for initial alignment */
#define EA_SYNC_EXT_PAD  (EA_MAX_OFFSET_S + 2.0) /* search slack beyond +-30 s */
#define EA_DRIFT_WIN_SEC 14                /* window length for background drift check */
#define EA_DRIFT_AFTER_S 45.0              /* wait before verifying gradual drift */
#define EA_DRIFT_FAST_S  8.0               /* sooner if FPS/duration ratio hinted at drift */

static const sbd_extaud_api *EA_API;
static int eaTried;

static int ea_load_api(void) {
  if (EA_API) return 1;
  if (eaTried) return 0;
  eaTried = 1;
  char *base = SDL_GetBasePath(), p[1200];
#ifdef __APPLE__
  snprintf(p, sizeof p, "%slibsbdts.dylib", base ? base : "");
#else
  snprintf(p, sizeof p, "%slibsbdts.so", base ? base : "");
#endif
  SDL_free(base);
  void *h = dlopen(p, RTLD_NOW | RTLD_LOCAL);
  if (!h) {
    fprintf(stderr, "[extaud] cannot load %s: %s\n", p, dlerror());
    return 0;
  }
  const sbd_extaud_api *(*get)(void) = (const sbd_extaud_api *(*)(void))dlsym(h, "sbd_extaud_get");
  if (!get || !get() || get()->api() != SBD_EXTAUD_VERSION) {
    fprintf(stderr, "[extaud] converter library does not provide sbd_extaud_get v%d\n", SBD_EXTAUD_VERSION);
    return 0;
  }
  EA_API = get();
  return 1;
}

int extaud_available(void) {
  if (EA_API) return 1;
  char *base = SDL_GetBasePath(), p[1200];
#ifdef __APPLE__
  snprintf(p, sizeof p, "%slibsbdts.dylib", base ? base : "");
#else
  snprintf(p, sizeof p, "%slibsbdts.so", base ? base : "");
#endif
  SDL_free(base);
  if (access(p, R_OK) != 0) return 0;
  return ea_load_api();
}

static double mono_now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

/* ---- Compact HTTP range reader (never blind-buffers megabytes of video) ---- */
typedef struct {
  char url[SB_URL_MAX];
  NetRange *net;
  long long size;
  unsigned char buf[EA_RD_CACHE];
  long long bufAt;
  int bufLen;
  volatile int *stop;
  long long bytesFetched;
} EaReader;

static int ea_rd_open(EaReader *r, const char *url, volatile int *stop) {
  memset(r, 0, sizeof *r);
  snprintf(r->url, sizeof r->url, "%s", url);
  r->size = -1;
  r->stop = stop;
  r->net = net_range_new();
  return r->net != NULL;
}

static void ea_rd_close(EaReader *r) {
  if (!r) return;
  net_range_free(r->net);
  r->net = NULL;
}

static int ea_rd_read(void *ud, long long pos, unsigned char *dst, int n) {
  EaReader *r = ud;
  if (!r || !r->net || pos < 0 || n <= 0) return -1;
  if (r->size > 0 && pos >= r->size) return 0;
  if (r->stop && *r->stop) return -1;

  if (pos >= r->bufAt && pos < r->bufAt + r->bufLen) {
    int off = (int)(pos - r->bufAt);
    int k = r->bufLen - off;
    if (k > n) k = n;
    memcpy(dst, r->buf + off, (size_t)k);
    return k;
  }

  int ask = n > EA_RD_CACHE ? n : EA_RD_CACHE;
  if (ask > (256 << 10)) ask = 256 << 10;
  for (int tries = 0; tries < 3; tries++) {
    if (r->stop && *r->stop) return -1;
    unsigned char *b = NULL; long g = 0; long long tot = -1; int st = 0;
    int e = net_range_get(r->net, r->url, pos, ask, &b, &g, &tot, &st, 12000);
    if (tot > 0) r->size = tot;
    if (g > 0) {
      r->bytesFetched += g;
      int keep = (int)(g < EA_RD_CACHE ? g : EA_RD_CACHE);
      memcpy(r->buf, b, (size_t)keep);
      r->bufAt = pos;
      r->bufLen = keep;
      int k = (int)(g < n ? g : n);
      memcpy(dst, b, (size_t)k);
      free(b);
      return k;
    }
    free(b);
    if (e == NR_OK || (r->size > 0 && pos >= r->size)) return 0;
    if (e != NR_NET && e != NR_TIMEOUT && e != NR_BUSY) return -1;
    SDL_Delay(250u << tries);
  }
  return -1;
}

/* ---- Refcounted session (one active + at most one preparing) ---- */
typedef struct EaSession {
  pthread_mutex_t mu;
  pthread_cond_t cv;
  int refs;
  unsigned gen;
  volatile int stop;

  /* Source descriptors */
  char extOrigUrl[SB_URL_MAX];
  char extUrl[SB_URL_MAX];
  char extName[160];
  char extAddon[96];
  char refUrl[SB_URL_MAX];
  double refStartTime;
  double refDur;
  double refFps;
  int refIsHls;
  int refIsLive;
  double refChaps[EA_MAX_CHAPS];
  int nRefChaps;

  /* Preparation result (written by prep thread under mu) */
  int prepState; /* 0 running, 1 ready, -1 failed, -2 cancelled */
  char stage[96];
  char err[160];
  sbd_extaud_info info;
  EaTimeline tl;
  EaAnchor anchor0;
  double fpsHintDrift;
  int hasFpsHint;

  /* Decoder & reader owned by play thread while running */
  EaReader rd;
  SbdExtAud *dec;
  int trackSwitchTo; /* -1 none, else audioOrd */
  double seekReq;    /* < 0 none, else target ext time (s) */
  int playRunning;
  int playPaused;    /* 1 when video is paused/buffering/settling */
  int playEof;

  /* Ring buffer shared between play thread (producer) and SDL callback (consumer) */
  int16_t *ring;
  int rHead;         /* consumer frame index */
  int rTail;         /* producer frame index */
  int rCount;        /* buffered frames */
  double rHeadPts;   /* exact ext timestamp (s) of frame at rHead */
  double rFrac;      /* fractional sample position in [0, 1) */
  int rHavePts;
  double rate;       /* effective playback rate: (1 + driftRate) * servo.rateAdj */
  float gain;        /* current output gain [0..1] (smoothly ramped) */
  float targetGain;  /* desired output gain [0..1] */
  int underrun;

  /* Background drift check */
  int driftCheckRunning;
  int driftCheckDone;
  int driftRecheckWanted;
  double activeAt;
  double lastDriftVid;
  double lastDriftResult;
  EaDriftResult pendingDrift;
  int pendingDriftReady;
} EaSession;

static EaSession *sess_ref(EaSession *s) {
  if (!s) return NULL;
  pthread_mutex_lock(&s->mu);
  s->refs++;
  pthread_mutex_unlock(&s->mu);
  return s;
}

static void sess_unref(EaSession *s) {
  if (!s) return;
  pthread_mutex_lock(&s->mu);
  int last = --s->refs == 0;
  pthread_mutex_unlock(&s->mu);
  if (!last) return;
  if (s->dec) { EA_API->close(s->dec); s->dec = NULL; }
  ea_rd_close(&s->rd);
  free(s->ring);
  pthread_cond_destroy(&s->cv);
  pthread_mutex_destroy(&s->mu);
  free(s);
}

/* ---- Global controller state (main thread owns pointers; locks guard shared fields) ---- */
static pthread_mutex_t gMu = PTHREAD_MUTEX_INITIALIZER;
static unsigned gGen;
static EaSession *gActive;   /* currently playing external audio */
static EaSession *gPrep;     /* currently opening/syncing external audio */
static EaSession *gFading;   /* retired session fading smoothly to zero before close */
static ExtAudState gState = EA_IDLE;
static char gStage[96];
static char gErr[160];
static EaServo gServo;
static double gLastTick;
static double gLastVidTime;
static double gFadeOutUntil; /* when stopping, wait briefly for smooth fade before closing SDL device */
static SDL_AudioDeviceID gDev;
static int gDevInit;
static EaSession *gCbSess;   /* guarded by SDL_LockAudioDevice / gMu */

/* ---- SDL2 Audio Callback (real-time, lock-light, click-free) ---- */
static void ea_audio_cb(void *ud, Uint8 *stream, int len) {
  (void)ud;
  int16_t *out = (int16_t *)stream;
  int frames = len / (int)(sizeof(int16_t) * EA_CH);
  memset(out, 0, (size_t)len);

  pthread_mutex_lock(&gMu);
  EaSession *s = gCbSess;
  if (!s || !s->ring) { pthread_mutex_unlock(&gMu); return; }
  pthread_mutex_lock(&s->mu);
  pthread_mutex_unlock(&gMu);

  const float rampStep = 1.0f / (float)(EA_RATE * 0.015); /* 15 ms click-free fade */
  int paused = s->playPaused;
  double rate = s->rate;
  if (rate < 0.90) rate = 0.90;
  if (rate > 1.10) rate = 1.10;
  float tgt = paused ? 0.0f : s->targetGain;
  float g = s->gain;

  /* When paused and already faded to zero, freeze ring head so buffer stays primed. */
  if (paused && g <= 0.0005f) {
    s->gain = 0.0f;
    pthread_mutex_unlock(&s->mu);
    return;
  }

  for (int i = 0; i < frames; i++) {
    if (g < tgt) { g += rampStep; if (g > tgt) g = tgt; }
    else if (g > tgt) { g -= rampStep; if (g < tgt) g = tgt; }

    if (s->rCount < 2) {
      s->underrun = 1;
      out[2 * i] = 0;
      out[2 * i + 1] = 0;
      continue;
    }
    s->underrun = 0;

    int i0 = s->rHead;
    int i1 = (i0 + 1) % EA_RING_FRAMES;
    float frac = (float)s->rFrac;
    float l = s->ring[2 * i0] * (1.0f - frac) + s->ring[2 * i1] * frac;
    float r = s->ring[2 * i0 + 1] * (1.0f - frac) + s->ring[2 * i1 + 1] * frac;
    int li = (int)lrintf(l * g);
    int ri = (int)lrintf(r * g);
    if (li > 32767) li = 32767; else if (li < -32768) li = -32768;
    if (ri > 32767) ri = 32767; else if (ri < -32768) ri = -32768;
    out[2 * i] = (int16_t)li;
    out[2 * i + 1] = (int16_t)ri;

    s->rFrac += rate;
    int adv = (int)floor(s->rFrac);
    if (adv > 0) {
      if (adv > s->rCount) adv = s->rCount;
      s->rHead = (s->rHead + adv) % EA_RING_FRAMES;
      s->rCount -= adv;
      s->rFrac -= adv;
      if (s->rHavePts) s->rHeadPts += (double)adv / (double)EA_RATE;
    }
  }
  s->gain = g;
  pthread_cond_signal(&s->cv);
  pthread_mutex_unlock(&s->mu);
}

static int ea_dev_open(void) {
  if (gDev) return 1;
  SDL_AudioSpec want, have;
  memset(&want, 0, sizeof want);
  want.freq = EA_RATE;
  want.format = AUDIO_S16SYS;
  want.channels = EA_CH;
  want.samples = 1024;
  want.callback = ea_audio_cb;
#ifdef SB_WEBOS
  /* PulseAudio mixer first on webOS — avoids DILE direct audio crash on webOS 4.5/5 (see ui/sound.c). */
  if (!SDL_WasInit(SDL_INIT_AUDIO)) {
    setenv("SDL_AUDIODRIVER", "pulseaudio", 1);
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
      gDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
      if (gDev) {
        gDevInit = 1;
        fprintf(stderr, "[extaud] audio device open (%s, %d Hz, %d ch)\n", SDL_GetCurrentAudioDriver(), have.freq, have.channels);
        SDL_PauseAudioDevice(gDev, 0);
        return 1;
      }
      fprintf(stderr, "[extaud] pulseaudio open failed: %s\n", SDL_GetError());
      SDL_QuitSubSystem(SDL_INIT_AUDIO);
    } else {
      fprintf(stderr, "[extaud] pulseaudio init failed: %s\n", SDL_GetError());
    }
    unsetenv("SDL_AUDIODRIVER");
  }
#endif
  if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
    fprintf(stderr, "[extaud] SDL audio init failed: %s\n", SDL_GetError());
    return 0;
  }
  gDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
  if (!gDev) {
    fprintf(stderr, "[extaud] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
    return 0;
  }
  gDevInit = 1;
  fprintf(stderr, "[extaud] audio device open (%s, %d Hz, %d ch)\n", SDL_GetCurrentAudioDriver(), have.freq, have.channels);
  SDL_PauseAudioDevice(gDev, 0);
  return 1;
}

static void ea_dev_close(void) {
  pthread_mutex_lock(&gMu);
  gCbSess = NULL;
  pthread_mutex_unlock(&gMu);
  if (gDev) {
    SDL_CloseAudioDevice(gDev);
    gDev = 0;
  }
  (void)gDevInit;
}

/* ---- Envelope capture helper (audio-only, bounded) ---- */
static int capture_env(const char *url, double startSec, double durSec, volatile int *stop, EaEnv *out, double *outFps,
                       double *outDur, double *outChaps, int *nChaps, char *err, int errn) {
  EaReader rd;
  if (!ea_rd_open(&rd, url, stop)) {
    if (err) snprintf(err, errn, "out of memory");
    return 0;
  }
  unsigned char b1;
  if (ea_rd_read(&rd, 0, &b1, 1) < 1) {
    if (err) snprintf(err, errn, "cannot read source");
    ea_rd_close(&rd);
    return 0;
  }
  SbdExtAud *dec = EA_API->open(ea_rd_read, &rd, rd.size, -1, stop, err, errn);
  if (!dec) {
    ea_rd_close(&rd);
    return 0;
  }
  const sbd_extaud_info *inf = EA_API->info(dec);
  if (outFps) *outFps = inf->videoFps;
  if (outDur) *outDur = inf->dur;
  if (outChaps && nChaps) {
    int nc = inf->nchaps < EA_MAX_CHAPS ? inf->nchaps : EA_MAX_CHAPS;
    for (int i = 0; i < nc; i++) outChaps[i] = inf->chaps[i].start;
    *nChaps = nc;
  }
  if (startSec < 0) startSec = 0;
  if (inf->dur > 0 && startSec >= inf->dur - 2.0) {
    startSec = inf->dur > durSec + 2.0 ? inf->dur - durSec - 2.0 : 0.0;
  }
  if (startSec > 0.1) EA_API->seek(dec, startSec);

  enum { CHUNK = 2048 };
  int16_t pcm[CHUNK * EA_CH];
  int envStarted = 0, totalFrames = 0;
  int maxFrames = (int)(durSec * EA_RATE);
  double pts = startSec;
  int ok = 0;
  while (totalFrames < maxFrames && !(stop && *stop)) {
    int got = EA_API->read_pcm(dec, pcm, CHUNK, &pts, stop);
    if (got == -2) break;
    if (got <= 0) break;
    if (!envStarted) {
      if (!ea_env_init(out, EA_RATE, pts, (int)durSec + 4)) break;
      envStarted = 1;
    }
    if (!ea_env_feed_s16_stereo(out, pcm, got)) break;
    totalFrames += got;
  }
  if (envStarted) {
    ea_env_flush(out);
    ok = out->n >= 600;
  }
  EA_API->close(dec);
  ea_rd_close(&rd);
  return ok;
}

/* ---- Background playback decoder thread ---- */
static void *play_thread(void *arg) {
  plat_thread_background(2);
  EaSession *s = arg;
  enum { CHUNK = 2048 };
  int16_t tmp[CHUNK * EA_CH];

  while (!s->stop) {
    pthread_mutex_lock(&s->mu);
    int sw = s->trackSwitchTo; s->trackSwitchTo = -1;
    double sk = s->seekReq; s->seekReq = -1.0;
    int rCount = s->rCount;
    int paused = s->playPaused;
    pthread_mutex_unlock(&s->mu);

    if (sw >= 0 && s->dec) {
      char err[128] = "";
      if (EA_API->select_track(s->dec, sw, err, sizeof err) == 0) {
        double at = sk >= 0 ? sk : 0;
        pthread_mutex_lock(&s->mu);
        if (at <= 0 && s->rHavePts) at = s->rHeadPts;
        s->rHead = s->rTail = s->rCount = 0;
        s->rFrac = 0;
        s->rHavePts = 0;
        s->playEof = 0;
        pthread_mutex_unlock(&s->mu);
        EA_API->seek(s->dec, at);
      } else {
        fprintf(stderr, "[extaud] track switch %d failed: %s\n", sw, err);
      }
      continue;
    }

    if (sk >= 0 && s->dec) {
      EA_API->seek(s->dec, sk);
      pthread_mutex_lock(&s->mu);
      s->rHead = s->rTail = s->rCount = 0;
      s->rFrac = 0;
      s->rHavePts = 0;
      s->playEof = 0;
      pthread_mutex_unlock(&s->mu);
      continue;
    }

    /* Keep buffer around ~2.5 s full (plenty for network jitter, tiny RAM). */
    int wantMax = paused ? EA_PREFILL_FR : (EA_RATE * 5 / 2);
    if (rCount >= wantMax || s->playEof || !s->dec) {
      pthread_mutex_lock(&s->mu);
      if (!s->stop && s->seekReq < 0 && s->trackSwitchTo < 0 && (s->rCount >= wantMax || s->playEof)) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 50000000L;
        if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        pthread_cond_timedwait(&s->cv, &s->mu, &ts);
      }
      pthread_mutex_unlock(&s->mu);
      continue;
    }

    double pts = 0;
    int got = EA_API->read_pcm(s->dec, tmp, CHUNK, &pts, &s->stop);
    if (got == -2 || s->stop) break;
    if (got < 0) {
      fprintf(stderr, "[extaud] decode read error\n");
      SDL_Delay(100);
      continue;
    }
    if (got == 0) {
      pthread_mutex_lock(&s->mu);
      s->playEof = 1;
      pthread_mutex_unlock(&s->mu);
      continue;
    }

    pthread_mutex_lock(&s->mu);
    if (!s->rHavePts) {
      s->rHeadPts = pts;
      s->rHavePts = 1;
    }
    int space = EA_RING_FRAMES - s->rCount;
    int put = got < space ? got : space;
    for (int i = 0; i < put; i++) {
      int idx = (s->rTail + i) % EA_RING_FRAMES;
      s->ring[2 * idx] = tmp[2 * i];
      s->ring[2 * idx + 1] = tmp[2 * i + 1];
    }
    s->rTail = (s->rTail + put) % EA_RING_FRAMES;
    s->rCount += put;
    pthread_mutex_unlock(&s->mu);
  }

  pthread_mutex_lock(&s->mu);
  s->playRunning = 0;
  pthread_mutex_unlock(&s->mu);
  sess_unref(s);
  return NULL;
}

/* ---- Background drift verification worker ---- */
static void *drift_thread(void *arg) {
  plat_thread_background(5);
  EaSession *s = arg;
  if (s->stop) goto done;

  double vidNow = s->lastDriftVid;
  EaAnchor a0 = s->anchor0;
  double predOff = ea_timeline_map(&s->tl, vidNow) - vidNow;
  double searchHalf = s->hasFpsHint ? 5.0 : 3.0;
  if (s->hasFpsHint && fabs(vidNow - a0.vidSec) > 10.0) {
    predOff = a0.offsetSec + (vidNow - a0.vidSec) * s->fpsHintDrift;
  }

  EaEnv refEnv, extEnv;
  memset(&refEnv, 0, sizeof refEnv);
  memset(&extEnv, 0, sizeof extEnv);
  char err[128] = "";

  double refStart = vidNow - EA_DRIFT_WIN_SEC * 0.5;
  if (refStart < 0) refStart = 0;
  double extStart = refStart + predOff - searchHalf - 1.5;
  if (extStart < 0) extStart = 0;
  double extDur = EA_DRIFT_WIN_SEC + 2.0 * searchHalf + 3.0;

  int okR = capture_env(s->refUrl, refStart, EA_DRIFT_WIN_SEC, &s->stop, &refEnv, NULL, NULL, NULL, NULL, err, sizeof err);
  int okE = okR && !s->stop && capture_env(s->extUrl, extStart, extDur, &s->stop, &extEnv, NULL, NULL, NULL, NULL, err, sizeof err);
  if (okR && okE && !s->stop) {
    EaAlignResult ar = ea_align_envelopes_near(&refEnv, &extEnv, predOff, searchHalf);
    if (ar.status == EA_SYNC_OK) {
      EaAnchor a1 = { ar.anchorVidSec, ar.offsetSec, ar.confidence };
      EaDriftResult dr = ea_drift_analyze(&a0, &a1);
      fprintf(stderr, "[extaud] drift check at %.1f s: off=%+.3f s (base %+.3f s, drift %+.4f%%, kind=%d, score=%.2f)\n",
              a1.vidSec, a1.offsetSec, dr.baseOffset, dr.driftRate * 100.0, dr.kind, ar.score);
      pthread_mutex_lock(&s->mu);
      if (!s->stop) {
        s->pendingDrift = dr;
        s->pendingDriftReady = 1;
        s->lastDriftResult = mono_now();
      }
      pthread_mutex_unlock(&s->mu);
    } else {
      fprintf(stderr, "[extaud] drift check inconclusive (%s, score=%.2f)\n", ea_sync_status_str(ar.status), ar.score);
    }
  }
  ea_env_free(&refEnv);
  ea_env_free(&extEnv);

done:
  pthread_mutex_lock(&s->mu);
  s->driftCheckRunning = 0;
  s->driftCheckDone = 1;
  pthread_mutex_unlock(&s->mu);
  sess_unref(s);
  return NULL;
}

/* ---- Preparation worker: open external metadata, run multi-tier alignment, prefill decoder ---- */
static void set_stage(EaSession *s, const char *txt) {
  pthread_mutex_lock(&s->mu);
  snprintf(s->stage, sizeof s->stage, "%s", txt);
  pthread_mutex_unlock(&s->mu);
}

static void *prep_thread(void *arg) {
  plat_thread_background(2);
  EaSession *s = arg;
  char err[160] = "";

  set_stage(s, T("Connecting to audio source…"));
  if (!ea_load_api()) {
    snprintf(err, sizeof err, "%s", T("External audio decoder isn’t available"));
    goto fail;
  }
  if (s->stop) goto cancelled;

  /* 1. Open external source metadata (no video bytes downloaded!). */
  if (!ea_rd_open(&s->rd, s->extUrl, &s->stop)) {
    snprintf(err, sizeof err, "%s", T("Out of memory"));
    goto fail;
  }
  unsigned char b1;
  if (ea_rd_read(&s->rd, 0, &b1, 1) < 1) {
    if (s->stop) goto cancelled;
    snprintf(err, sizeof err, "%s", T("Couldn’t reach this audio source"));
    goto fail;
  }
  s->dec = EA_API->open(ea_rd_read, &s->rd, s->rd.size, -1, &s->stop, err, sizeof err);
  if (s->stop) goto cancelled;
  if (!s->dec) {
    if (!err[0]) snprintf(err, sizeof err, "%s", T("No playable audio track found"));
    goto fail;
  }
  s->info = *EA_API->info(s->dec);
  fprintf(stderr, "[extaud] opened %s: %d track(s), dur=%.1f s, vfps=%.3f, mkv=%d, audioOnly=%d, videoSkip=%d, chaps=%d\n",
          s->extName, s->info.ntracks, s->info.dur, s->info.videoFps,
          s->info.isMkv, s->info.isAudioOnly, s->info.videoSkipOn, s->info.nchaps);

  /* Detect potential FPS speedup drift from container metadata (corroborated by duration!). */
  double fpsDrift = 0.0;
  if (ea_fps_ratio_hint(s->refFps, s->info.videoFps, s->refDur, s->info.dur, &fpsDrift)) {
    s->fpsHintDrift = fpsDrift;
    s->hasFpsHint = 1;
    fprintf(stderr, "[extaud] metadata FPS ratio hint: %.3f vs %.3f -> %+.4f%%\n",
            s->refFps, s->info.videoFps, fpsDrift * 100.0);
  }

  /* 2. Synchronize against the currently playing video timeline (+-30 s bound). */
  set_stage(s, T("Synchronizing audio…"));
  EaAlignResult ar;
  memset(&ar, 0, sizeof ar);
  ar.status = EA_SYNC_BAD_INPUT;

  double refCenter = s->refStartTime;
  if (s->refDur > 0 && refCenter > s->refDur - 10.0) refCenter = s->refDur > 25.0 ? s->refDur - 25.0 : 0.0;
  if (refCenter < 0) refCenter = 0;

  /* Tier 1: Acoustic envelope cross-correlation (works across languages, codecs, channel layouts, volumes!). */
  if (!s->refIsLive && !s->refIsHls && s->refUrl[0]) {
    EaEnv refEnv, extEnv;
    memset(&refEnv, 0, sizeof refEnv);
    memset(&extEnv, 0, sizeof extEnv);
    double refWinStart = refCenter - EA_SYNC_REF_SEC * 0.5;
    if (refWinStart < 0) refWinStart = 0;
    char rErr[128] = "";
    double refFpsRead = 0, refDurRead = 0;
    double rChaps[EA_MAX_CHAPS]; int nrChaps = 0;
    int gotRef = capture_env(s->refUrl, refWinStart, EA_SYNC_REF_SEC, &s->stop, &refEnv,
                             &refFpsRead, &refDurRead, rChaps, &nrChaps, rErr, sizeof rErr);
    if (s->stop) { ea_env_free(&refEnv); goto cancelled; }

    /* Refine FPS hint if reference container reported metadata we didn't have yet. */
    if (!s->hasFpsHint && refFpsRead > 0 && ea_fps_ratio_hint(refFpsRead, s->info.videoFps, refDurRead > 0 ? refDurRead : s->refDur, s->info.dur, &fpsDrift)) {
      s->fpsHintDrift = fpsDrift;
      s->hasFpsHint = 1;
      fprintf(stderr, "[extaud] ref container FPS ratio hint: %.3f vs %.3f -> %+.4f%%\n",
              refFpsRead, s->info.videoFps, fpsDrift * 100.0);
    }

    if (gotRef) {
      double extWinStart = refWinStart - EA_SYNC_EXT_PAD;
      if (extWinStart < 0) extWinStart = 0;
      double extWinDur = EA_SYNC_REF_SEC + 2.0 * EA_SYNC_EXT_PAD;
      /* Shift search window if FPS speedup would already exceed +-30 s far into the movie. */
      double expectedPrior = s->hasFpsHint ? refCenter * s->fpsHintDrift : 0.0;
      if (s->hasFpsHint && fabs(expectedPrior) > 5.0) {
        extWinStart = refWinStart + expectedPrior - EA_SYNC_EXT_PAD;
        if (extWinStart < 0) extWinStart = 0;
      }
      int gotExt = capture_env(s->extUrl, extWinStart, extWinDur, &s->stop, &extEnv,
                               NULL, NULL, NULL, NULL, err, sizeof err);
      if (s->stop) { ea_env_free(&refEnv); ea_env_free(&extEnv); goto cancelled; }
      if (gotExt) {
        if (s->hasFpsHint && fabs(expectedPrior) > 5.0) {
          ar = ea_align_envelopes_near(&refEnv, &extEnv, expectedPrior, EA_MAX_OFFSET_S);
        } else {
          ar = ea_align_envelopes(&refEnv, &extEnv, EA_MAX_OFFSET_S);
        }
        fprintf(stderr, "[extaud] audio NCC align: status=%s off=%+.3f s score=%.3f second=%.3f z=%.2f conf=%.2f\n",
                ea_sync_status_str(ar.status), ar.offsetSec, ar.score, ar.secondScore, ar.zScore, ar.confidence);
      }
    } else {
      fprintf(stderr, "[extaud] reference audio unavailable (%s), trying chapter fallback\n", rErr);
    }
    ea_env_free(&refEnv);
    ea_env_free(&extEnv);

    /* Tier 2 fallback: chapter interval matching if acoustic align wasn't available. */
    if (ar.status == EA_SYNC_BAD_INPUT && s->info.nchaps >= 3) {
      double eChaps[EA_MAX_CHAPS];
      for (int i = 0; i < s->info.nchaps; i++) eChaps[i] = s->info.chaps[i].start;
      const double *vc = nrChaps >= 3 ? rChaps : s->refChaps;
      int nvc = nrChaps >= 3 ? nrChaps : s->nRefChaps;
      if (nvc >= 3) {
        ar = ea_align_chapters(vc, nvc, eChaps, s->info.nchaps, EA_MAX_OFFSET_S);
        fprintf(stderr, "[extaud] chapter align: status=%s off=%+.3f s conf=%.2f\n",
                ea_sync_status_str(ar.status), ar.offsetSec, ar.confidence);
      }
    }
  } else if (s->info.nchaps >= 3 && s->nRefChaps >= 3) {
    /* Live/HLS playing source: only chapter metadata alignment is possible. */
    double eChaps[EA_MAX_CHAPS];
    for (int i = 0; i < s->info.nchaps; i++) eChaps[i] = s->info.chaps[i].start;
    ar = ea_align_chapters(s->refChaps, s->nRefChaps, eChaps, s->info.nchaps, EA_MAX_OFFSET_S);
  }

  if (s->stop) goto cancelled;

  if (ar.status != EA_SYNC_OK) {
    if (ar.status == EA_SYNC_OUT_OF_RANGE)
      snprintf(err, sizeof err, "%s", T("Audio offset exceeds ±30 s — try another source"));
    else if (ar.status == EA_SYNC_SILENCE)
      snprintf(err, sizeof err, "%s", T("Too quiet to align — try again during dialogue"));
    else if (ar.status == EA_SYNC_LOW_CONF)
      snprintf(err, sizeof err, "%s", T("Couldn’t sync audio reliably — try another source"));
    else
      snprintf(err, sizeof err, "%s", T("Couldn’t align these two sources"));
    goto fail;
  }

  /* 3. Populate timeline model & prefill ring buffer so switching is instantaneous and glitch-free. */
  memset(&s->tl, 0, sizeof s->tl);
  s->tl.anchorVid = ar.anchorVidSec;
  s->tl.anchorExt = ar.anchorVidSec + ar.offsetSec;
  s->tl.driftRate = s->hasFpsHint ? s->fpsHintDrift : 0.0;
  s->tl.confidence = ar.confidence;
  s->tl.method = ar.method;
  s->tl.kind = s->hasFpsHint ? EA_MODEL_DRIFT : EA_MODEL_FIXED;
  s->tl.anchorCount = 1;
  s->anchor0.vidSec = ar.anchorVidSec;
  s->anchor0.offsetSec = ar.offsetSec;
  s->anchor0.confidence = ar.confidence;

  s->ring = calloc(EA_RING_FRAMES * EA_CH, sizeof(int16_t));
  if (!s->ring) { snprintf(err, sizeof err, "%s", T("Out of memory")); goto fail; }
  s->rate = 1.0 + s->tl.driftRate;
  s->seekReq = -1.0;
  s->trackSwitchTo = -1;

  double startExt = ea_timeline_map(&s->tl, s->refStartTime);
  if (EA_API->seek(s->dec, startExt) < 0) {
    snprintf(err, sizeof err, "%s", T("Couldn’t seek inside this audio source"));
    goto fail;
  }
  {
    enum { CHUNK = 2048 };
    int16_t tmp[CHUNK * EA_CH];
    int filled = 0;
    double pts = startExt;
    while (filled < EA_PREFILL_FR && !s->stop) {
      int got = EA_API->read_pcm(s->dec, tmp, CHUNK, &pts, &s->stop);
      if (got == -2 || s->stop) goto cancelled;
      if (got <= 0) break;
      if (!s->rHavePts) { s->rHeadPts = pts; s->rHavePts = 1; }
      int put = got < (EA_RING_FRAMES - filled) ? got : (EA_RING_FRAMES - filled);
      memcpy(s->ring + filled * EA_CH, tmp, (size_t)(put * EA_CH) * sizeof(int16_t));
      filled += put;
    }
    s->rTail = filled % EA_RING_FRAMES;
    s->rCount = filled;
  }
  if (s->stop) goto cancelled;

  pthread_mutex_lock(&s->mu);
  s->prepState = 1;
  snprintf(s->stage, sizeof s->stage, "%s", T("Synced"));
  pthread_mutex_unlock(&s->mu);
  sess_unref(s);
  return NULL;

cancelled:
  pthread_mutex_lock(&s->mu);
  s->prepState = -2;
  pthread_mutex_unlock(&s->mu);
  sess_unref(s);
  return NULL;

fail:
  fprintf(stderr, "[extaud] prepare failed: %s\n", err);
  pthread_mutex_lock(&s->mu);
  s->prepState = -1;
  snprintf(s->err, sizeof s->err, "%s", err[0] ? err : T("Couldn’t load external audio"));
  pthread_mutex_unlock(&s->mu);
  sess_unref(s);
  return NULL;
}

/* ---- Public API ---- */
int extaud_start(const Stream *src, const ExtAudRef *ref) {
  if (!src || !src->url[0] || !ref) return 0;
  if (!strncmp(src->url, "p2p://", 6)) {
    pthread_mutex_lock(&gMu);
    gState = EA_ERROR;
    snprintf(gErr, sizeof gErr, "%s", T("Select a direct or debrid source for external audio"));
    pthread_mutex_unlock(&gMu);
    return 0;
  }
  if (!extaud_available()) {
    pthread_mutex_lock(&gMu);
    gState = EA_ERROR;
    snprintf(gErr, sizeof gErr, "%s", T("External audio decoder isn’t available"));
    pthread_mutex_unlock(&gMu);
    return 0;
  }

  /* Cancel any previous in-flight preparation (active audio stays running until new one succeeds!). */
  pthread_mutex_lock(&gMu);
  EaSession *oldPrep = gPrep;
  gPrep = NULL;
  unsigned gen = ++gGen;
  gState = EA_OPENING;
  snprintf(gStage, sizeof gStage, "%s", T("Connecting to audio source…"));
  gErr[0] = 0;
  pthread_mutex_unlock(&gMu);
  if (oldPrep) {
    oldPrep->stop = 1;
    sess_unref(oldPrep);
  }

  EaSession *s = calloc(1, sizeof *s);
  if (!s) return 0;
  pthread_mutex_init(&s->mu, NULL);
  pthread_cond_init(&s->cv, NULL);
  s->refs = 2; /* gPrep + prep_thread */
  s->gen = gen;
  s->trackSwitchTo = -1;
  s->seekReq = -1.0;

  snprintf(s->extOrigUrl, sizeof s->extOrigUrl, "%s", src->url);
  if ((src->hdrs[0] || src->rhdrs[0]) && !strncmp(src->url, "http", 4)) {
    hproxy_url(src->url, src->hdrs, src->rhdrs, s->extUrl, sizeof s->extUrl);
  } else {
    snprintf(s->extUrl, sizeof s->extUrl, "%s", src->url);
  }
  {
    const char *nm = src->name[0] ? src->name : src->addon;
    const char *nl = strchr(nm, '\n');
    snprintf(s->extName, sizeof s->extName, "%.*s", nl ? (int)(nl - nm) : (int)strlen(nm), nm);
    snprintf(s->extAddon, sizeof s->extAddon, "%s", src->addon);
  }
  if (ref->url && ref->url[0]) {
    if ((ref->hdrs && ref->hdrs[0]) || (ref->rhdrs && ref->rhdrs[0])) {
      hproxy_url(ref->url, ref->hdrs, ref->rhdrs, s->refUrl, sizeof s->refUrl);
    } else {
      snprintf(s->refUrl, sizeof s->refUrl, "%s", ref->url);
    }
  }
  s->refStartTime = ref->curTime > 0 ? ref->curTime : 0;
  s->refDur = ref->duration;
  s->refFps = ref->fps;
  s->refIsHls = ref->isHls;
  s->refIsLive = ref->isLive;
  if (ref->chaps && ref->nchaps > 0) {
    int nc = ref->nchaps < EA_MAX_CHAPS ? ref->nchaps : EA_MAX_CHAPS;
    memcpy(s->refChaps, ref->chaps, (size_t)nc * sizeof(double));
    s->nRefChaps = nc;
  }

  pthread_mutex_lock(&gMu);
  gPrep = s;
  pthread_mutex_unlock(&gMu);

  pthread_t th;
  if (pthread_create(&th, NULL, prep_thread, s) != 0) {
    pthread_mutex_lock(&gMu);
    if (gPrep == s) gPrep = NULL;
    gState = EA_ERROR;
    snprintf(gErr, sizeof gErr, "%s", T("Couldn’t start audio sync"));
    pthread_mutex_unlock(&gMu);
    s->refs = 1;
    sess_unref(s);
    return 0;
  }
  pthread_detach(th);
  return 1;
}

void extaud_cancel(void) {
  pthread_mutex_lock(&gMu);
  EaSession *p = gPrep;
  gPrep = NULL;
  if (p) {
    gGen++;
    gState = gActive ? EA_ACTIVE : EA_IDLE;
    gErr[0] = 0;
    gStage[0] = 0;
  }
  pthread_mutex_unlock(&gMu);
  if (p) {
    p->stop = 1;
    sess_unref(p);
    fprintf(stderr, "[extaud] preparation cancelled\n");
  }
}

void extaud_stop(int immediate) {
  pthread_mutex_lock(&gMu);
  EaSession *p = gPrep; gPrep = NULL;
  EaSession *a = gActive; gActive = NULL;
  EaSession *oldFade = gFading; gFading = NULL;
  gGen++;
  gState = EA_IDLE;
  gErr[0] = 0;
  gStage[0] = 0;
  if (immediate || !a) {
    gCbSess = NULL;
    gFadeOutUntil = 0;
  } else {
    pthread_mutex_lock(&a->mu);
    a->targetGain = 0.0f;
    pthread_mutex_unlock(&a->mu);
    gFading = a;
    gFadeOutUntil = mono_now() + 0.06; /* 15 ms ramp + 45 ms margin for click-free stop */
  }
  pthread_mutex_unlock(&gMu);

  if (p) { p->stop = 1; sess_unref(p); }
  if (immediate && (oldFade || a)) ea_dev_close();
  if (oldFade) { oldFade->stop = 1; sess_unref(oldFade); }
  if (a) {
    video_set_volume(100, immediate ? 0 : 150);
    if (immediate) {
      a->stop = 1;
      pthread_mutex_lock(&a->mu);
      pthread_cond_signal(&a->cv);
      pthread_mutex_unlock(&a->mu);
      sess_unref(a);
    }
    fprintf(stderr, "[extaud] stopped, restored original audio\n");
  }
}

void extaud_tick(float dt, double vidTime, double vidDur, double vidFps, VidState vs, int settling, int vidLive,
                 const double *vidChaps, int nVidChaps) {
  (void)dt; (void)vidDur; (void)vidFps; (void)vidChaps; (void)nVidChaps;
  double now = mono_now();
  double dtReal = gLastTick > 0 ? now - gLastTick : 0.016;
  if (dtReal < 0.001) dtReal = 0.001;
  if (dtReal > 0.25) dtReal = 0.25;
  gLastTick = now;

  if (gFadeOutUntil > 0 && now >= gFadeOutUntil) {
    pthread_mutex_lock(&gMu);
    EaSession *f = gFading;
    gFading = NULL;
    gFadeOutUntil = 0;
    if (!gActive) gCbSess = NULL;
    pthread_mutex_unlock(&gMu);
    if (f) {
      f->stop = 1;
      pthread_mutex_lock(&f->mu);
      pthread_cond_signal(&f->cv);
      pthread_mutex_unlock(&f->mu);
      pthread_mutex_lock(&gMu);
      int closeDev = !gActive;
      pthread_mutex_unlock(&gMu);
      if (closeDev) ea_dev_close();
      sess_unref(f);
    }
  }

  /* 1. Poll in-flight preparation worker. */
  pthread_mutex_lock(&gMu);
  EaSession *p = gPrep;
  if (p) {
    pthread_mutex_lock(&p->mu);
    int ps = p->prepState;
    char stTxt[96], errTxt[160];
    snprintf(stTxt, sizeof stTxt, "%s", p->stage);
    snprintf(errTxt, sizeof errTxt, "%s", p->err);
    pthread_mutex_unlock(&p->mu);

    if (ps == 0) {
      gState = strstr(stTxt, "Sync") ? EA_SYNCING : EA_OPENING;
      snprintf(gStage, sizeof gStage, "%s", stTxt);
      pthread_mutex_unlock(&gMu);
    } else if (ps == 1) {
      /* Ready! Open SDL audio device, retire previous active session, crossfade seamlessly! */
      gPrep = NULL;
      EaSession *old = gActive;
      if (!ea_dev_open()) {
        gState = old ? EA_ACTIVE : EA_ERROR;
        snprintf(gErr, sizeof gErr, "%s", T("Couldn’t open TV audio output"));
        pthread_mutex_unlock(&gMu);
        p->stop = 1;
        sess_unref(p);
      } else {
        /* Seek precisely to live playhead if video kept advancing during sync! */
        double targetNow = ea_timeline_map(&p->tl, vidTime);
        pthread_mutex_lock(&p->mu);
        if (fabs(targetNow - p->rHeadPts) > 0.25) {
          p->seekReq = targetNow;
        }
        p->targetGain = 1.0f;
        p->gain = 0.0f;
        p->playPaused = (!vidLive || vs != VID_PLAYING || settling);
        p->activeAt = now;
        p->refs++; /* play_thread */
        p->playRunning = 1;
        pthread_mutex_unlock(&p->mu);

        pthread_t th;
        if (pthread_create(&th, NULL, play_thread, p) != 0) {
          pthread_mutex_lock(&p->mu);
          p->refs--;
          p->playRunning = 0;
          pthread_mutex_unlock(&p->mu);
          gState = old ? EA_ACTIVE : EA_ERROR;
          snprintf(gErr, sizeof gErr, "%s", T("Couldn’t start audio playback"));
          pthread_mutex_unlock(&gMu);
          p->stop = 1;
          sess_unref(p);
        } else {
          pthread_detach(th);
          gActive = p;
          gCbSess = p;
          gState = EA_ACTIVE;
          gErr[0] = 0;
          snprintf(gStage, sizeof gStage, "%s", T("Synced"));
          ea_servo_reset(&gServo, now);
          gLastVidTime = vidTime;
          pthread_mutex_unlock(&gMu);

          if (old) {
            old->stop = 1;
            pthread_mutex_lock(&old->mu);
            pthread_cond_signal(&old->cv);
            pthread_mutex_unlock(&old->mu);
            sess_unref(old);
          }
          /* Smoothly crossfade original video audio down while external audio ramps up. */
          video_set_volume(0, 180);
          fprintf(stderr, "[extaud] ACTIVE: %s (off=%+.3f s, conf=%.2f, drift=%+.4f%%)\n",
                  p->extName, ea_timeline_map(&p->tl, vidTime) - vidTime, p->tl.confidence, p->tl.driftRate * 100.0);
        }
      }
    } else {
      gPrep = NULL;
      gState = (ps == -2 || gActive) ? (gActive ? EA_ACTIVE : EA_IDLE) : EA_ERROR;
      if (ps == -1) snprintf(gErr, sizeof gErr, "%s", errTxt[0] ? errTxt : T("Couldn’t sync audio"));
      pthread_mutex_unlock(&gMu);
      sess_unref(p);
    }
  } else {
    pthread_mutex_unlock(&gMu);
  }

  /* 2. Drive active session: pause/buffering/seek tracking, clock servo, background drift verification. */
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive ? sess_ref(gActive) : NULL;
  pthread_mutex_unlock(&gMu);
  if (!a) return;

  /* Apply any completed background drift measurement cleanly. */
  pthread_mutex_lock(&a->mu);
  if (a->pendingDriftReady) {
    a->pendingDriftReady = 0;
    EaDriftResult dr = a->pendingDrift;
    ea_timeline_apply_drift(&a->tl, &a->anchor0, &dr);
    if (dr.kind == EA_MODEL_CUT_MISMATCH) {
      fprintf(stderr, "[extaud] structural cut difference detected — re-seeking to local anchor\n");
      a->seekReq = ea_timeline_map(&a->tl, vidTime);
      pthread_cond_signal(&a->cv);
    }
  }
  double targetExt = ea_timeline_map(&a->tl, vidTime);
  double playedExt = a->rHavePts ? a->rHeadPts : targetExt;
  double driftBase = 1.0 + a->tl.driftRate;
  int shouldPause = (!vidLive || vs != VID_PLAYING || settling);
  a->playPaused = shouldPause;
  pthread_mutex_unlock(&a->mu);

  /* Detect large seek jump to trigger a background cut/sync re-verification. */
  if (fabs(vidTime - gLastVidTime) > 30.0 && !settling) {
    pthread_mutex_lock(&a->mu);
    a->driftRecheckWanted = 1;
    pthread_mutex_unlock(&a->mu);
  }
  gLastVidTime = vidTime;

  if (!shouldPause) {
    double rateAdj = 1.0;
    EaServoAction act = ea_servo_update(&gServo, now, dtReal, vidTime, targetExt, playedExt, settling, &rateAdj);
    pthread_mutex_lock(&a->mu);
    if (act == EA_SERVO_RESEEK) {
      a->seekReq = targetExt;
      a->rate = driftBase;
      pthread_cond_signal(&a->cv);
      fprintf(stderr, "[extaud] servo re-seek: vid=%.2f target=%.2f played=%.2f\n", vidTime, targetExt, playedExt);
    } else {
      a->rate = driftBase * rateAdj;
    }
    pthread_mutex_unlock(&a->mu);

    /* Launch one-shot background drift verification after playing steadily. */
    pthread_mutex_lock(&a->mu);
    double waitS = a->hasFpsHint ? EA_DRIFT_FAST_S : EA_DRIFT_AFTER_S;
    int wantCheck = !a->driftCheckRunning && !a->refIsHls && !a->refIsLive &&
                    ((!a->driftCheckDone && now - a->activeAt >= waitS && fabs(vidTime - a->anchor0.vidSec) >= 20.0) ||
                     (a->driftRecheckWanted && now - a->lastDriftResult >= 10.0));
    if (wantCheck) {
      a->driftCheckRunning = 1;
      a->driftRecheckWanted = 0;
      a->lastDriftVid = vidTime;
      a->refs++;
      pthread_mutex_unlock(&a->mu);
      pthread_t th;
      if (pthread_create(&th, NULL, drift_thread, a) != 0) {
        pthread_mutex_lock(&a->mu);
        a->driftCheckRunning = 0;
        a->driftCheckDone = 1;
        a->refs--;
        pthread_mutex_unlock(&a->mu);
      } else {
        pthread_detach(th);
      }
    } else {
      pthread_mutex_unlock(&a->mu);
    }
  } else {
    ea_servo_reset(&gServo, now);
  }

  sess_unref(a);
}

ExtAudState extaud_state(void) {
  pthread_mutex_lock(&gMu);
  ExtAudState s = gState;
  pthread_mutex_unlock(&gMu);
  return s;
}

int extaud_is_preparing(void) {
  pthread_mutex_lock(&gMu);
  int r = gPrep != NULL;
  pthread_mutex_unlock(&gMu);
  return r;
}

int extaud_is_active(void) {
  pthread_mutex_lock(&gMu);
  int r = gActive != NULL;
  pthread_mutex_unlock(&gMu);
  return r;
}

const char *extaud_stage_text(void) {
  static char buf[96];
  pthread_mutex_lock(&gMu);
  snprintf(buf, sizeof buf, "%s", gStage);
  pthread_mutex_unlock(&gMu);
  return buf;
}

const char *extaud_error_text(void) {
  static char buf[160];
  pthread_mutex_lock(&gMu);
  snprintf(buf, sizeof buf, "%s", gErr);
  pthread_mutex_unlock(&gMu);
  return buf;
}

const char *extaud_source_url(void) {
  static char buf[SB_URL_MAX];
  pthread_mutex_lock(&gMu);
  snprintf(buf, sizeof buf, "%s", gActive ? gActive->extOrigUrl : "");
  pthread_mutex_unlock(&gMu);
  return buf;
}

const char *extaud_pending_url(void) {
  static char buf[SB_URL_MAX];
  pthread_mutex_lock(&gMu);
  snprintf(buf, sizeof buf, "%s", gPrep ? gPrep->extOrigUrl : "");
  pthread_mutex_unlock(&gMu);
  return buf;
}

const char *extaud_source_name(void) {
  static char buf[160];
  pthread_mutex_lock(&gMu);
  snprintf(buf, sizeof buf, "%s", gActive ? gActive->extName : "");
  pthread_mutex_unlock(&gMu);
  return buf;
}

const char *extaud_source_addon(void) {
  static char buf[96];
  pthread_mutex_lock(&gMu);
  snprintf(buf, sizeof buf, "%s", gActive ? gActive->extAddon : "");
  pthread_mutex_unlock(&gMu);
  return buf;
}

int extaud_tracks(ExtAudTrack *out, int max) {
  if (!out || max <= 0) return 0;
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  if (!a) { pthread_mutex_unlock(&gMu); return 0; }
  pthread_mutex_lock(&a->mu);
  int n = a->info.ntracks < max ? a->info.ntracks : max;
  for (int i = 0; i < n; i++) {
    out[i].ord = a->info.tracks[i].ord;
    out[i].channels = a->info.tracks[i].channels;
    out[i].sampleRate = a->info.tracks[i].sampleRate;
    out[i].def = a->info.tracks[i].def;
    snprintf(out[i].lang, sizeof out[i].lang, "%s", a->info.tracks[i].lang);
    snprintf(out[i].codec, sizeof out[i].codec, "%s", a->info.tracks[i].codec);
    snprintf(out[i].title, sizeof out[i].title, "%s", a->info.tracks[i].title);
  }
  pthread_mutex_unlock(&a->mu);
  pthread_mutex_unlock(&gMu);
  return n;
}

int extaud_current_track(void) {
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  int r = -1;
  if (a) { pthread_mutex_lock(&a->mu); r = a->info.selOrd; pthread_mutex_unlock(&a->mu); }
  pthread_mutex_unlock(&gMu);
  return r;
}

int extaud_select_track(int ord) {
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  if (!a) { pthread_mutex_unlock(&gMu); return 0; }
  pthread_mutex_lock(&a->mu);
  if (ord < 0 || ord >= a->info.ntracks) { pthread_mutex_unlock(&a->mu); pthread_mutex_unlock(&gMu); return 0; }
  a->trackSwitchTo = ord;
  a->info.selOrd = ord;
  pthread_cond_signal(&a->cv);
  pthread_mutex_unlock(&a->mu);
  pthread_mutex_unlock(&gMu);
  return 1;
}

double extaud_offset(void) {
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  double off = 0;
  if (a) {
    pthread_mutex_lock(&a->mu);
    off = (a->tl.anchorExt - a->tl.anchorVid) + a->tl.manualOffset;
    pthread_mutex_unlock(&a->mu);
  }
  pthread_mutex_unlock(&gMu);
  return off;
}

double extaud_drift_pct(void) {
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  double d = 0;
  if (a) { pthread_mutex_lock(&a->mu); d = a->tl.driftRate * 100.0; pthread_mutex_unlock(&a->mu); }
  pthread_mutex_unlock(&gMu);
  return d;
}

float extaud_confidence(void) {
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  float c = 0;
  if (a) { pthread_mutex_lock(&a->mu); c = a->tl.confidence; pthread_mutex_unlock(&a->mu); }
  pthread_mutex_unlock(&gMu);
  return c;
}

double extaud_manual_offset(void) {
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  double m = 0;
  if (a) { pthread_mutex_lock(&a->mu); m = a->tl.manualOffset; pthread_mutex_unlock(&a->mu); }
  pthread_mutex_unlock(&gMu);
  return m;
}

void extaud_set_manual_offset(double sec) {
  if (sec > EA_MAX_OFFSET_S) sec = EA_MAX_OFFSET_S;
  if (sec < -EA_MAX_OFFSET_S) sec = -EA_MAX_OFFSET_S;
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  if (a) {
    pthread_mutex_lock(&a->mu);
    double delta = sec - a->tl.manualOffset;
    a->tl.manualOffset = sec;
    if (fabs(delta) > 0.25 && a->rHavePts) {
      a->seekReq = a->rHeadPts + delta;
      if (a->seekReq < 0) a->seekReq = 0;
      pthread_cond_signal(&a->cv);
    }
    pthread_mutex_unlock(&a->mu);
  }
  pthread_mutex_unlock(&gMu);
}

void extaud_summary(char *out, size_t cap) {
  if (!out || !cap) return;
  out[0] = 0;
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  if (!a) { pthread_mutex_unlock(&gMu); return; }
  pthread_mutex_lock(&a->mu);
  int ord = a->info.selOrd;
  char codec[16] = ""; int ch = 0;
  if (ord >= 0 && ord < a->info.ntracks) {
    for (int i = 0; a->info.tracks[ord].codec[i] && i < 15; i++)
      codec[i] = (char)toupper((unsigned char)a->info.tracks[ord].codec[i]);
    ch = a->info.tracks[ord].channels;
  }
  double off = (a->tl.anchorExt - a->tl.anchorVid) + a->tl.manualOffset;
  double dr = a->tl.driftRate * 100.0;
  pthread_mutex_unlock(&a->mu);
  pthread_mutex_unlock(&gMu);

  const char *chs = ch >= 8 ? " 7.1" : ch >= 6 ? " 5.1" : ch == 2 ? " 2.0" : ch == 1 ? " 1.0" : "";
  if (fabs(dr) >= 0.02)
    snprintf(out, cap, "%s%s · %+.2f s · drift %+.2f%%", codec[0] ? codec : "Audio", chs, off, dr);
  else
    snprintf(out, cap, "%s%s · %+.2f s", codec[0] ? codec : "Audio", chs, off);
}

int extaud_nerd_line(char *out, size_t cap) {
  if (!out || !cap) return 0;
  pthread_mutex_lock(&gMu);
  EaSession *a = gActive;
  if (!a) { pthread_mutex_unlock(&gMu); return 0; }
  pthread_mutex_lock(&a->mu);
  double off = (a->tl.anchorExt - a->tl.anchorVid) + a->tl.manualOffset;
  double dr = a->tl.driftRate * 100.0;
  float conf = a->tl.confidence;
  int bufMs = a->rCount * 1000 / EA_RATE;
  double bytesMb = a->rd.bytesFetched / 1048576.0;
  int skip = a->info.videoSkipOn;
  pthread_mutex_unlock(&a->mu);
  pthread_mutex_unlock(&gMu);

  snprintf(out, cap, "ext audio  %+.2fs  drift %+.2f%%  conf %.0f%%  buf %dms  %.1fMB%s",
           off, dr, conf * 100.0f, bufMs, bytesMb, skip ? " (audio-only)" : "");
  return 1;
}
