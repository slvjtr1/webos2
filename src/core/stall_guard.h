/* Deterministic 4-step stall/buffering recovery state machine (no oscillation, scene-preserving). */
#ifndef SB_STALL_GUARD_H
#define SB_STALL_GUARD_H

#include <stdint.h>

enum {
  STALL_CAUSE_NONE = 0,
  STALL_CAUSE_NET  = 1,
  STALL_CAUSE_DECODE = 2
};

enum {
  STALL_ACT_NONE = 0,
  STALL_ACT_STEP1_RECOVER = 1,       /* Pause background work, reconnect/adjust buffer */
  STALL_ACT_STEP2_LIGHTER_SAME = 2,  /* Switch automatically to lighter stream at same resolution & cut */
  STALL_ACT_STEP3_LOWER_RES = 3,     /* Lower resolution automatically preserving pos/audio/sub/delay */
  STALL_ACT_STEP3_PROMPT = 4,        /* Unverified cut/edition: prompt user instead of blind auto-switch */
  STALL_ACT_ROLLBACK = 5,            /* Switched target errored quickly: revert to last working source */
  STALL_ACT_EXHAUSTED = 6            /* Cooldown/max switches hit or no better option: honest status */
};

typedef struct {
  int idx;
  int resHeight;        /* e.g. 2160, 1080, 720 */
  long long sizeBytes;
  double durationSec;   /* <= 0 if unknown */
  int season, episode;  /* -1 if film */
  int supported;        /* 1 if playable by TV caps */
  int unverifiedCut;    /* 1 if external cut/edition cannot be assumed identical without metadata */
  const char *label;    /* stream name + filename */
} SgCandidate;

typedef struct {
  double nowSec;
  int playing, buffering, manualPaused, seeking, initialLoading, liveOrTrailer;
  int curIdx;
  int curResHeight;
  long long curSizeBytes;
  double curDurationSec;
  int curSeason, curEpisode;
  const char *curLabel;
  double netBps, requiredBps;
  long long bufferAheadBytes;
  int playbackErrorAfterSwitch; /* 1 if current source failed right after auto-switch */
} SgSample;

typedef struct {
  int step1Tried;
  int autoSwitches;
  int maxSwitches;
  double cooldownSec;
  double lastSwitchAt;
  double stallSince;
  double recoverAt;
  int lastWorkingIdx;
  double lastWorkingPos;
  int activeSwitchIdx;
  double switchedAt;
  uint64_t triedMask;
  int cause;
  int exhausted;
} StallGuard;

typedef struct {
  int action;
  int targetIdx;
  int cause;
  const char *reason;
} SgDecision;

void sg_init(StallGuard *g, int curIdx);
void sg_mark_tried(StallGuard *g, int idx);
void sg_note_working(StallGuard *g, int idx, double posSec);
int  sg_cut_compatible(const SgSample *cur, const SgCandidate *cand);
SgDecision sg_step(StallGuard *g, const SgSample *s, const SgCandidate *cands, int nCands);

#endif
