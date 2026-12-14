#include "core/voicesync.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

int main(void) {
  VoiceWindow w = { .start = 100, .n = 480 };
  int16_t samples[400];
  for (int i = 0; i < 400; i++) samples[i] = (int16_t)(10000 * sin(i*.48));
  float speech = voice_energy(samples);
  assert(speech > 1);
  int starts[] = { 15, 53, 127, 168, 250, 289, 368, 417 };
  int lengths[] = { 23, 41, 15, 50, 17, 26, 29, 42 };
  Cue cues[8] = {0};
  double offset = 0;
  for (int k = 0; k < 8; k++) {
    for (int j = starts[k]; j < starts[k] + lengths[k]; j++) w.energy[j] = speech;
    cues[k].s = w.start + starts[k]*.05 - 1.75;
    cues[k].e = cues[k].s + lengths[k]*.05;
  }
  assert(voice_match(&w, cues, 8, &offset) && fabs(offset-1.75)<.01);
  for (int k = 0; k < 8; k++) { cues[k].s += 4; cues[k].e += 4; }
  assert(voice_match(&w, cues, 8, &offset) && fabs(offset+2.25)<.01);
  assert(!voice_match(&w, cues, 4, &offset));
  for (int i = 0; i < w.n; i++) w.energy[i] = 0;
  assert(!voice_match(&w, cues, 8, &offset));
  for (int i = 0; i < w.n; i++) w.energy[i] = i%60 < 30 ? speech : 0;
  for (int i = 0; i < 8; i++) { cues[i].s = 100+3*i; cues[i].e = 101.5+3*i; }
  assert(!voice_match(&w, cues, 8, &offset));
  VoiceDrift drift = {0};
  assert(!voice_confirm(&drift, 10, .6, &offset));
  assert(voice_confirm(&drift, 74, .65, &offset) && fabs(offset-.35)<.01);
  assert(!voice_confirm(&drift, 132, -.5, &offset));
  assert(!voice_confirm(&drift, 200, .55, &offset));
  assert(!voice_confirm(&drift, 270, 2, &offset));
  assert(!voice_initial(&drift, 10, 2.5, &offset));
  assert(!voice_initial(&drift, 20, 2.5, &offset));
  assert(!voice_initial(&drift, 50, -1.5, &offset));
  assert(voice_initial(&drift, 80, -1.6, &offset) && fabs(offset+1.55) < .001);
  assert(!voice_initial(&drift, 110, .1, &offset));
  assert(voice_initial(&drift, 140, .05, &offset) && offset == 0);
  puts("PASS voice envelope, positive/negative offset, silence, ambiguity, drift");
}
