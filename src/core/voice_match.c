#include "core/voicesync.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Local, language-independent envelope. Suppress bass and high-frequency hiss
   with a pair of short one-pole filters before calculating log energy. */
float voice_energy(const int16_t *samples) {
  float low = 0, band = 0, power = 0;
  for (int i = 0; i < 400; i++) {
    low += .15f * (samples[i] - low);
    band += .76f * (samples[i] - low - band);
    power += band * band;
  }
  return log1pf(power / 400);
}

int voice_match(const VoiceWindow *w, const Cue *c, int n, double *offset) {
  enum { RANGE = 160 }; /* +/- 8 seconds */
  if (!c || n < 5 || w->n < 400 || w->n > VOICE_BINS) return 0;
  unsigned char mask[VOICE_BINS + 2 * RANGE] = {0};
  for (int i = 0; i < n; i++) {
    double a = (c[i].s - w->start) * 20 + RANGE, b = (c[i].e - w->start) * 20 + RANGE;
    if (!(a < sizeof mask && b > 0 && b > a)) continue;
    int lo = (int)fmax(0, round(a)), hi = (int)fmin(sizeof mask, round(b));
    if (hi > lo) memset(mask + lo, 1, hi - lo);
  }
  double prefix[VOICE_BINS + 1] = {0}, sq = 0;
  for (int i = 0; i < w->n; i++) {
    double x = w->energy[i];
    prefix[i+1] = prefix[i] + x;
    sq += x*x;
  }
  double sum = prefix[w->n], variance = sq - sum*sum/w->n;
  if (!(variance > w->n * .35)) return 0;
  double score[2*RANGE+1] = {0}, peak = 0, other = 0;
  int best = 0;
  for (int k = 0; k <= 2*RANGE; k++) {
    int on = 0, starts = 0;
    double xy = 0;
    const unsigned char *m = mask + 2*RANGE - k;
    for (int i = 0; i < w->n; i++) if (m[i]) {
      if (i && !m[i-1]) starts++;
      on++; xy += w->energy[i];
    }
    if (starts < 5 || on < w->n/6 || on > w->n*.83) continue;
    score[k] = (xy - sum*on/w->n) / sqrt(variance * on * (1.0 - (double)on/w->n));
    if (score[k] > peak) { peak = score[k]; best = k; }
  }
  for (int k = 0; k <= 2*RANGE; k++)
    if (abs(k-best) >= 12 && score[k] > other) other = score[k];
  if (peak < .54 || peak-other < .14 || best == 0 || best == 2*RANGE) return 0;
  *offset = (best - RANGE) * .05;
  return 1;
}

/* A single loud passage can look like speech. Require the same lag in
   two non-overlapping sections before changing the viewer's timing. */
int voice_initial(VoiceDrift *d, double at, double delta, double *step) {
  if (!isfinite(delta) || !isfinite(at)) return 0;
  if (!d->count || at - d->last < 24 || at - d->last > 120 || fabs(delta - d->candidate) > .25) {
    d->candidate = delta; d->last = at; d->count = 1; return 0;
  }
  *step = .5 * (delta + d->candidate);
  if (fabs(*step) < .15) *step = 0;
  d->count = 0;
  return 1;
}

/* Never chase one ambiguous pause. Correct gradual drift only after two
   separate windows agree. A large jump needs a fresh manual sync. */
int voice_confirm(VoiceDrift *d, double at, double delta, double *step) {
  if (fabs(delta) < .18 || fabs(delta) > 1.5) { d->count = 0; return 0; }
  if (!d->count || at - d->last < 20 || at - d->last > 240 || fabs(delta-d->candidate) > .2) {
    d->candidate = delta; d->last = at; d->count = 1; return 0;
  }
  *step = fmax(-.35, fmin(.35, (delta+d->candidate)*.5));
  d->count = 0;
  return 1;
}
