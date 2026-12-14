#ifndef SB_VOICESYNC_H
#define SB_VOICESYNC_H
#include "core/subs.h"
#include <stdint.h>
/* Speech activity in 50 ms bins. Positive offset delays the subtitle. */
#define VOICE_BINS 600
typedef struct { double start; int n; float energy[VOICE_BINS]; } VoiceWindow;
typedef struct { int count; double last, candidate; } VoiceDrift;
float voice_energy(const int16_t *samples);
int voice_match(const VoiceWindow *w, const Cue *c, int n, double *offset);
int voice_initial(VoiceDrift *d, double at, double delta, double *step);
int voice_confirm(VoiceDrift *d, double at, double delta, double *step);
void voice_start(void *session, int track, const char *codec, const unsigned char *extra, int len, double now);
struct MkvSession;
void mkv_voice_start(struct MkvSession *s, int ord, double now);
int voice_active(void);
void voice_stop(void);
int voice_wants(void *session, int track);
void voice_feed(void *session, int track, double time, const unsigned char *bytes, long n);
int voice_take(VoiceWindow *out);
#endif
