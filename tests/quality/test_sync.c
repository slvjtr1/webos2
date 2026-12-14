/* Isolate the threaded timing engine from the device, network and SDL. */
#include <assert.h>
#include <time.h>
#define SB_PLAT_H
void plat_thread_background(int priority) { (void)priority; }
#include "core/subsync.c"

static Cue captions[80], reference[80];
static SyncLine embedded[80];
static char text[80][100];
static int requests;
int net_stream_sync(const char *url, int timeout, NetSink sink, void *ud) {
  requests++;
  return sink((const unsigned char *)"test", 4, ud) ? 200 : 0;
}
void addon_extra_add(char *a, size_t b, const char *c, const char *d) { abort(); }
void addon_url(char *a, size_t b, const char *c, const char *d, const char *e, const char *f, const char *g) { abort(); }
int subs_os_hash(const char *u, double *s, char h[17]) { abort(); }
void subs_entry_facts(SubEntry *e, const struct cJSON *s) { abort(); }
const char *subs_lang_canon(const char *c, char *o, size_t n) { snprintf(o, n, "%s", c); return o; }
int subs_parse_body(const unsigned char *b, size_t len, Cue **out) {
  *out = malloc(sizeof reference); memcpy(*out, reference, sizeof reference); return 80;
}
void subs_free(Cue *c, int n) { free(c); }

static SyncResult result(SubSync *job) {
  SyncResult r;
  assert(job);
  time_t deadline = time(NULL) + 8;
  while (!subsync_poll(job, &r)) assert(time(NULL) < deadline);
  subsync_drop(job);
  return r;
}
static void generate(double scale, double shift) {
  double t = 20;
  for (int i = 0; i < 80; i++) {
    snprintf(text[i], sizeof text[i], "word%d name%d place%d story%d", i, i+2, i+9, i+17);
    t += 2.1 + ((i*i+7*i) % 23) * .1;
    captions[i] = (Cue){ t, t+1.4, text[i] };
    reference[i] = (Cue){ t*scale+shift, (t+1.4)*scale+shift, text[i] };
    embedded[i] = (SyncLine){ reference[i].s, reference[i].e, reference[i].t };
  }
}
int main(void) {
  generate(1, 3.25);
  SyncResult r = result(subsync_start(captions, 80, embedded, 80, 145));
  assert(r.st == SYNC_OK && fabs(r.d-3.25) < .05);
  generate(25/23.976, -2.25);
  r = result(subsync_start(captions, 80, embedded, 80, 145));
  assert(r.st == SYNC_OK && fabs(r.d+2.25) < .1 && fabs(r.f-25/23.976)<.001);
  r = result(subsync_start(captions, 3, embedded, 80, 145));
  assert(r.st == SYNC_NOSUB);
  generate(1, -3);
  SubQuery q = {.filename="Example.S01E04.WEB-DL.mkv"};
  SyncRef refs[] = {{.url="wrong", .rel="Example.S01E03", .hm=1},
                    {.url="random", .rel="other"}};
  r = result(subsync_start_ref(captions, 80, 145, &q, "current", "eng", refs, 2));
  assert(r.st != SYNC_OK && requests == 1);
  refs[1].hm = 1;
  r = result(subsync_start_ref(captions, 80, 145, &q, "current", "eng", refs, 2));
  assert(r.st == SYNC_OK && fabs(r.d+3)<.05 && requests == 2);
  puts("PASS threaded subtitle timing, frame-rate drift, weak evidence, wrong episode and hash match");
}
