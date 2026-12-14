/* Manual-only audio probe. Read compressed packets already passing the
   Matroska relay. No microphone, second stream, storage or web service. */
#include "core/voicesync.h"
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
  char caps[320];
  unsigned char data[];
} Batch;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
  void *session;
  int track, ready, busy;
  unsigned generation;
  double after;
  char caps[320];
  Batch *batch;
  VoiceWindow window;
} V;

/* GStreamer is optional on webOS. Only load its public API for a requested
   sync and accept a result only if the decoded duration matches the file. */
static int decode(Batch *b, VoiceWindow *out) {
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
      if (have == sizeof frame) { out->energy[out->n++] = voice_energy(frame); have = 0; }
    }
    gst_mini_object_unref(sample);
  }
  ok = out->n >= 400 && fabs(out->n*.05 - (b->last - b->first)) < .15;
done:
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
  int ok = decode(b, &w);
  pthread_mutex_lock(&lock);
  V.busy = 0;
  if (b->generation == V.generation) {
    if (ok) { V.window = w; V.ready = 1; }
    else { V.session = NULL; __atomic_store_n(&activeTrack, 0, __ATOMIC_RELAXED); }
  }
  pthread_mutex_unlock(&lock);
  free(b);
  return NULL;
}

void voice_stop(void) {
  pthread_mutex_lock(&lock);
  __atomic_add_fetch(&V.generation, 1, __ATOMIC_RELAXED);
  __atomic_store_n(&activeTrack, 0, __ATOMIC_RELAXED);
  V.session = NULL; V.ready = 0;
  free(V.batch); V.batch = NULL;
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
  } else return;
  pthread_mutex_lock(&lock);
  V.session = session; V.track = track; V.after = now - 2;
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
