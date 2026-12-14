/* Manual-only audio probe. Read compressed packets already passing the
   Matroska relay. No microphone, second stream, storage or web service. */
#include "core/voicesync.h"
#include "core/sbdts.h"
#include "core/sub_smart.h"
#include "platform/plat.h"
#include <pthread.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <dlfcn.h>
#include <math.h>

#define MAX_PACKETS 1800
#define MAX_BYTES (4u << 20)
typedef struct {
  unsigned generation;
  int count;
  unsigned size[MAX_PACKETS], used;
  double first, last;
  char codec[32];
  unsigned char extra[256];
  int extraLen;
  char caps[320];
  unsigned char data[];
} Batch;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  void *session;
  int track, ready, busy;
  unsigned generation;
  double after;
  char codec[32];
  unsigned char extra[256];
  int extraLen;
  char caps[320];
  Batch *batch;
  VoiceWindow window;
  float *pcm16k;
  int npcm16k;
  double pcmStart;
} V;

static const sbd_aud_api *load_sbd_aud(void) {
  static const sbd_aud_api *cached = NULL;
  static int tried = 0;
  if (tried) return cached;
  tried = 1;
  char *base = SDL_GetBasePath();
  char p[512];
  void *h = NULL;
  if (base && *base) {
    snprintf(p, sizeof p, "%slibsbdts.so", base);
    h = dlopen(p, RTLD_LAZY | RTLD_LOCAL);
  }
  SDL_free(base);
  if (!h) h = dlopen("libsbdts.so", RTLD_LAZY | RTLD_LOCAL);
  if (!h) return NULL;
  const sbd_aud_api *(*get)(void) = (const sbd_aud_api *(*)(void))(uintptr_t)dlsym(h, "sbd_aud_get");
  if (!get) return NULL;
  const sbd_aud_api *a = get();
  if (a && a->api && a->api() == SBD_AUD_VERSION) cached = a;
  return cached;
}

static void fill_rms_bins_16k(const float *pcm, int nsamp, double start_s, VoiceWindow *out) {
  memset(out, 0, sizeof *out);
  out->start = start_s;
  int nb = nsamp / 800; /* 50 ms at 16 kHz = 800 samples */
  if (nb > VOICE_BINS) nb = VOICE_BINS;
  for (int b = 0; b < nb; b++) {
    int16_t tmp[400];
    const float *src = pcm + b * 800;
    for (int i = 0; i < 400; i++) {
      float v = 0.5f * (src[i * 2] + src[i * 2 + 1]) * 32767.0f;
      if (v > 32767.0f) v = 32767.0f;
      if (v < -32768.0f) v = -32768.0f;
      tmp[i] = (int16_t)v;
    }
    out->energy[b] = voice_energy(tmp);
  }
  out->n = nb;
}

static int decode_sbd(Batch *b, VoiceWindow *out, float **pcm_out, int *nsamp_out) {
  const sbd_aud_api *aud = load_sbd_aud();
  if (!aud || !b->codec[0]) return 0;
  void *dec = aud->open(b->codec, b->extraLen ? b->extra : NULL, b->extraLen, 0, 48000);
  if (!dec) return 0;

  int max_samp = 30 * SBA_SAMPLE_RATE;
  float *pcm = (float *)malloc((size_t)max_samp * sizeof *pcm);
  if (!pcm) { aud->close(dec); return 0; }

  int got = 0;
  size_t off = 0;
  for (int i = 0; i < b->count && got < max_samp; i++) {
    if (b->generation != __atomic_load_n(&V.generation, __ATOMIC_RELAXED)) {
      free(pcm); aud->close(dec); return 0;
    }
    int r = aud->decode(dec, b->data + off, (int)b->size[i], pcm + got, max_samp - got);
    if (r > 0) got += r;
    off += b->size[i];
  }
  aud->close(dec);

  double dur_got = (double)got / SBA_SAMPLE_RATE;
  double dur_exp = b->last - b->first;
  if (got < 8 * SBA_SAMPLE_RATE || fabs(dur_got - dur_exp) > 0.35) {
    free(pcm);
    return 0;
  }

  SmartVadStats st;
  if (smart_vad_available() && smart_vad_analyze(pcm, got, b->first, out, NULL, 0, &st) >= 0 && out->n > 0) {
    /* real Silero VAD bins populated */
  } else {
    fill_rms_bins_16k(pcm, got, b->first, out);
  }
  *pcm_out = pcm;
  *nsamp_out = got;
  return out->n >= 160;
}

/* GStreamer fallback if libsbdts sbd_aud_get is absent. */
static int decode(Batch *b, VoiceWindow *out, float **pcm_out, int *nsamp_out) {
  *pcm_out = NULL;
  *nsamp_out = 0;
  if (decode_sbd(b, out, pcm_out, nsamp_out)) return 1;
  if (!b->caps[0]) return 0;
  static void *gst, *app; /* serialized by V.busy */
  if (!gst) gst = dlopen("libgstreamer-1.0.so.0", RTLD_NOW | RTLD_LOCAL);
  if (!app) app = dlopen("libgstapp-1.0.so.0", RTLD_NOW | RTLD_LOCAL);
  if (!gst || !app) return 0;
#define API(lib, ret, name, args) ret (*name) args = (void *)dlsym(lib, #name); if (!name) return 0
  API(gst, int, gst_init_check, (int *, char ***, void **));
  API(gst, void *, gst_parse_launch, (const char *, void **));
  API(gst, void *, gst_bin_get_by_name, (void *, const char *));
  API(gst, int, gst_element_set_state, (void *, int));
  API(gst, void *, gst_buffer_new_allocate, (void *, size_t, void *));
  API(gst, size_t, gst_buffer_fill, (void *, size_t, const void *, size_t));
  API(gst, size_t, gst_buffer_extract, (void *, size_t, void *, size_t));
  API(gst, void *, gst_sample_get_buffer, (void *));
  API(gst, void, gst_mini_object_unref, (void *));
  API(gst, void, gst_object_unref, (void *));
  API(app, int, gst_app_src_push_buffer, (void *, void *));
  API(app, int, gst_app_src_end_of_stream, (void *));
  API(app, void *, gst_app_sink_try_pull_sample, (void *, uint64_t));
#undef API
  if (!gst_init_check(NULL, NULL, NULL)) return 0;
  char desc[640];
  snprintf(desc, sizeof desc, "appsrc name=input format=time caps=\"%s\" ! decodebin ! "
           "audioconvert ! audioresample ! audio/x-raw,format=S16LE,channels=1,rate=8000 ! "
           "appsink name=output max-buffers=12 sync=false", b->caps);
  void *pipe = gst_parse_launch(desc, NULL);
  if (!pipe) return 0;
  void *src = gst_bin_get_by_name(pipe, "input"), *sink = gst_bin_get_by_name(pipe, "output");
  int ok = 0;
  int max_16k = VOICE_BINS * 800;
  float *pcm = NULL;
  int got_16k = 0;
  if (!src || !sink || !gst_element_set_state(pipe, 4)) goto done;
  size_t off = 0;
  for (int i = 0; i < b->count; ++i) {
    if (b->generation != __atomic_load_n(&V.generation, __ATOMIC_RELAXED)) goto done;
    size_t n = b->size[i];
    void *buf = gst_buffer_new_allocate(NULL, n, NULL);
    if (!buf) goto done;
    if (gst_buffer_fill(buf, 0, b->data + off, n) != n) { gst_mini_object_unref(buf); goto done; }
    if (gst_app_src_push_buffer(src, buf)) goto done;
    off += n;
  }
  if (gst_app_src_end_of_stream(src)) goto done;
  int16_t frame[400]; size_t have = 0;
  pcm = malloc((size_t)max_16k * sizeof *pcm);
  out->start = b->first;
  for (int i = 0; i < 3500 && out->n < VOICE_BINS; ++i) {
    if (b->generation != __atomic_load_n(&V.generation, __ATOMIC_RELAXED)) goto done;
    void *sample = gst_app_sink_try_pull_sample(sink, 1000000000ULL);
    if (!sample) break;
    void *buf = gst_sample_get_buffer(sample);
    size_t pos = 0, n;
    while (buf && out->n < VOICE_BINS &&
           (n = gst_buffer_extract(buf, pos, (unsigned char *)frame + have, sizeof frame - have))) {
      pos += n; have += n;
      if (have == sizeof frame) {
        out->energy[out->n++] = voice_energy(frame);
        if (pcm && got_16k + 800 <= max_16k)
          got_16k += smart_resample_s16_to_16k(frame, 400, 8000, 1, pcm + got_16k, max_16k - got_16k);
        have = 0;
      }
    }
    gst_mini_object_unref(sample);
  }
  ok = out->n >= 400 && fabs(out->n*.05 - (b->last - b->first)) < .15;
  if (ok && pcm && got_16k > 0) {
    SmartVadStats st;
    if (smart_vad_available()) (void)smart_vad_analyze(pcm, got_16k, b->first, out, NULL, 0, &st);
    *pcm_out = pcm; *nsamp_out = got_16k; pcm = NULL;
  }
done:
  free(pcm);
  /* Release all pipeline references before allowing another probe. */
  gst_element_set_state(pipe, 1);
  if (sink) gst_object_unref(sink);
  if (src) gst_object_unref(src);
  gst_object_unref(pipe);
  return ok;
}

static int activeTrack;
int voice_active(void) { return __atomic_load_n(&activeTrack, __ATOMIC_RELAXED); }

static void *worker(void *arg) {
  Batch *b = arg;
  plat_thread_background(8);
  VoiceWindow w = {0};
  float *pcm = NULL;
  int npcm = 0;
  int ok = decode(b, &w, &pcm, &npcm);
  pthread_mutex_lock(&lock);
  V.busy = 0;
  if (b->generation == V.generation && ok) {
    V.window = w; V.ready = 1;
    free(V.pcm16k);
    V.pcm16k = pcm;
    V.npcm16k = npcm;
    V.pcmStart = b->first;
    pcm = NULL;
  } else if (b->generation == V.generation) {
    V.session = NULL;
    __atomic_store_n(&activeTrack, 0, __ATOMIC_RELAXED);
  }
  pthread_mutex_unlock(&lock);
  free(pcm);
  free(b);
  return NULL;
}

void voice_stop(void) {
  pthread_mutex_lock(&lock);
  __atomic_add_fetch(&V.generation, 1, __ATOMIC_RELAXED);
  __atomic_store_n(&activeTrack, 0, __ATOMIC_RELAXED);
  V.session = NULL; V.ready = 0;
  free(V.batch); V.batch = NULL;
  free(V.pcm16k); V.pcm16k = NULL; V.npcm16k = 0;
  pthread_mutex_unlock(&lock);
}

void voice_start(void *session, int track, const char *codec, const unsigned char *extra, int len, double now) {
  voice_stop();
  char caps[320] = "";
  if (!strcmp(codec, "A_AC3")) strcpy(caps, "audio/x-ac3,framed=true");
  else if (!strcmp(codec, "A_EAC3")) strcpy(caps, "audio/x-eac3,framed=true");
  else if (!strcmp(codec, "A_DTS")) strcpy(caps, "audio/x-dts,framed=true");
  else if (!strcmp(codec, "A_MPEG/L3")) strcpy(caps, "audio/mpeg,mpegversion=1,layer=3");
  else if (!strncmp(codec, "A_AAC", 5) && extra && len > 0 && len <= 64) {
    strcpy(caps, "audio/mpeg,mpegversion=4,stream-format=raw,framed=true,codec_data=(buffer)");
    for (int i = 0; i < len; i++) snprintf(caps + strlen(caps), 3, "%02x", extra[i]);
  }
  int sbd_ok = (!strcmp(codec, "A_TRUEHD") || !strcmp(codec, "A_MLP") ||
                !strcmp(codec, "A_OPUS") || !strcmp(codec, "A_VORBIS") ||
                !strcmp(codec, "A_FLAC") || !strcmp(codec, "A_MPEG/L2") ||
                !strncmp(codec, "A_AAC", 5) || !strcmp(codec, "A_AC3") ||
                !strcmp(codec, "A_EAC3") || !strncmp(codec, "A_DTS", 5) ||
                !strcmp(codec, "A_MPEG/L3"));
  if (!caps[0] && (!sbd_ok || !load_sbd_aud())) return;

  pthread_mutex_lock(&lock);
  V.session = session; V.track = track; V.after = now - 2;
  snprintf(V.codec, sizeof V.codec, "%s", codec ? codec : "");
  V.extraLen = (extra && len > 0 && len <= (int)sizeof V.extra) ? len : 0;
  if (V.extraLen > 0) memcpy(V.extra, extra, (size_t)V.extraLen);
  strcpy(V.caps, caps);
  __atomic_store_n(&activeTrack, track, __ATOMIC_RELAXED);
  pthread_mutex_unlock(&lock);
}

int voice_wants(void *session, int track) {
  int a = voice_active();
  if (!a || (track && track != a)) return 0;
  pthread_mutex_lock(&lock);
  int yes = V.session == session && (!track || V.track == track) && !V.busy && !V.ready;
  pthread_mutex_unlock(&lock);
  return yes;
}

void voice_feed(void *session, int track, double t, const unsigned char *p, long n) {
  if (n <= 0 || n > 65536 || !isfinite(t)) return;
  pthread_mutex_lock(&lock);
  if (V.session != session || V.track != track || V.busy || V.ready || t < V.after) goto done;
  if (!V.batch) {
    V.batch = malloc(sizeof(Batch) + MAX_BYTES);
    if (!V.batch) { V.session = NULL; goto done; }
    V.batch->count = V.batch->used = 0;
    V.batch->generation = V.generation;
    snprintf(V.batch->codec, sizeof V.batch->codec, "%s", V.codec);
    V.batch->extraLen = V.extraLen;
    if (V.extraLen > 0) memcpy(V.batch->extra, V.extra, (size_t)V.extraLen);
    strcpy(V.batch->caps, V.caps);
  }
  Batch *b = V.batch;
  if (b->count && t <= b->last) goto done;
  if (b->count && t - b->last > .18) b->used = b->count = 0;
  if (b->used + n > MAX_BYTES || b->count >= MAX_PACKETS) {
    free(b); V.batch = NULL; V.session = NULL; goto done;
  }
  if (!b->count) b->first = t;
  b->last = t;
  memcpy(b->data + b->used, p, n);
  b->used += n; b->size[b->count++] = n;
  if (t - b->first >= 24) {
    pthread_t thread;
    V.batch = NULL; V.after = t + 4;
    if (pthread_create(&thread, NULL, worker, b)) { V.session = NULL; free(b); }
    else { V.busy = 1; pthread_detach(thread); }
  }
done:
  if (!V.session) __atomic_store_n(&activeTrack, 0, __ATOMIC_RELAXED);
  pthread_mutex_unlock(&lock);
}
int voice_take(VoiceWindow *out) {
  pthread_mutex_lock(&lock);
  int ready = V.ready;
  if (ready) { *out = V.window; V.ready = 0; }
  pthread_mutex_unlock(&lock);
  return ready;
}
int voice_take_audio(double *start_s, float **pcm16k_out, int *n_samples_out) {
  if (!pcm16k_out || !n_samples_out) return 0;
  *pcm16k_out = NULL; *n_samples_out = 0;
  pthread_mutex_lock(&lock);
  int has = V.pcm16k != NULL && V.npcm16k > 0;
  if (has) {
    if (start_s) *start_s = V.pcmStart;
    *pcm16k_out = V.pcm16k;
    *n_samples_out = V.npcm16k;
    V.pcm16k = NULL;
    V.npcm16k = 0;
  }
  pthread_mutex_unlock(&lock);
  return has;
}
