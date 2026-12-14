#include "core/stall_guard.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void lower_str(const char *s, char *out, size_t cap) {
  size_t i = 0;
  if (s) for (; s[i] && i + 1 < cap; i++) out[i] = (char)tolower((unsigned char)s[i]);
  out[i] = 0;
}

static unsigned cut_flags(const char *label) {
  static const char *TAGS[] = {
    "extended", "director", "theatrical", "unrated", "uncut",
    "remaster", "imax", "open.matte", "open matte", "3d", "sbs", "cam", "telesync"
  };
  char low[512];
  lower_str(label, low, sizeof low);
  unsigned m = 0;
  for (unsigned i = 0; i < (unsigned)(sizeof TAGS / sizeof *TAGS); i++) {
    if (strstr(low, TAGS[i])) m |= (1u << i);
  }
  return m;
}

void sg_init(StallGuard *g, int curIdx) {
  memset(g, 0, sizeof *g);
  g->maxSwitches = 3;
  g->cooldownSec = 20.0;
  g->lastWorkingIdx = curIdx;
  g->activeSwitchIdx = -1;
  if (curIdx >= 0 && curIdx < 64) g->triedMask = (1ULL << curIdx);
}

void sg_mark_tried(StallGuard *g, int idx) {
  if (idx >= 0 && idx < 64) g->triedMask |= (1ULL << idx);
}

void sg_note_working(StallGuard *g, int idx, double posSec) {
  if (idx >= 0) {
    g->lastWorkingIdx = idx;
    g->lastWorkingPos = posSec;
  }
  g->stallSince = 0;
}

/* Returns: 1 verified compatible cut, 0 uncertain (ask user), -1 incompatible */
int sg_cut_compatible(const SgSample *cur, const SgCandidate *cand) {
  if (!cur || !cand || !cand->supported) return -1;
  if (cur->curEpisode > 0 || cand->episode > 0) {
    if (cur->curSeason != cand->season || cur->curEpisode != cand->episode) return -1;
  }
  unsigned cfA = cut_flags(cur->curLabel);
  unsigned cfB = cut_flags(cand->label);
  if (cfA != cfB) return 0; /* Different cut keywords (e.g. Extended vs Theatrical) -> never blind switch */
  if (cand->unverifiedCut) return 0;
  if (cur->curDurationSec > 60 && cand->durationSec > 60) {
    double diff = fabs(cur->curDurationSec - cand->durationSec);
    double limit = cur->curDurationSec * 0.02;
    if (limit < 15.0) limit = 15.0;
    if (diff > limit) return 0;
    return 1;
  }
  /* Without duration proof on films > 0 bytes: require similar or clearly non-conflicting same-release label */
  if (cur->curDurationSec > 60 && cand->durationSec <= 0) return 0;
  return 1;
}

static int pick_lighter(const StallGuard *g, const SgSample *s, const SgCandidate *cands, int nCands,
                        int wantResMin, int wantResMax, int *needPromptOut) {
  int bestVerified = -1; long long bestVerifiedSz = 0;
  int bestPrompt = -1;   long long bestPromptSz = 0;
  for (int i = 0; i < nCands; i++) {
    const SgCandidate *c = &cands[i];
    if (c->idx == s->curIdx || !c->supported) continue;
    if (c->idx >= 0 && c->idx < 64 && (g->triedMask & (1ULL << c->idx))) continue;
    if (c->resHeight < wantResMin || c->resHeight > wantResMax) continue;
    /* Must actually be meaningfully lighter (>= 12% smaller when same resolution, or smaller bitrate on step-down) */
    if (wantResMin == wantResMax && s->curSizeBytes > 0 && c->sizeBytes > 0 &&
        c->sizeBytes >= s->curSizeBytes * 88 / 100) continue;
    int compat = sg_cut_compatible(s, c);
    if (compat < 0) continue;
    long long keySz = c->sizeBytes > 0 ? c->sizeBytes : (1LL << 60);
    if (compat == 1) {
      if (bestVerified < 0 || c->resHeight > cands[bestVerified].resHeight ||
          (c->resHeight == cands[bestVerified].resHeight && keySz < bestVerifiedSz)) {
        bestVerified = i; bestVerifiedSz = keySz;
      }
    } else if (needPromptOut) {
      if (bestPrompt < 0 || c->resHeight > cands[bestPrompt].resHeight ||
          (c->resHeight == cands[bestPrompt].resHeight && keySz < bestPromptSz)) {
        bestPrompt = i; bestPromptSz = keySz;
      }
    }
  }
  if (bestVerified >= 0) {
    if (needPromptOut) *needPromptOut = 0;
    return cands[bestVerified].idx;
  }
  if (bestPrompt >= 0 && needPromptOut) {
    *needPromptOut = 1;
    return cands[bestPrompt].idx;
  }
  return -1;
}

SgDecision sg_step(StallGuard *g, const SgSample *s, const SgCandidate *cands, int nCands) {
  SgDecision out = { STALL_ACT_NONE, -1, STALL_CAUSE_NONE, "" };
  if (!g || !s) return out;

  /* 4. Rollback if an auto-switched target failed shortly after switch */
  if (s->playbackErrorAfterSwitch && g->activeSwitchIdx >= 0 && g->lastWorkingIdx >= 0 &&
      g->activeSwitchIdx != g->lastWorkingIdx && (s->nowSec - g->switchedAt) <= 18.0) {
    sg_mark_tried(g, s->curIdx);
    out.action = STALL_ACT_ROLLBACK;
    out.targetIdx = g->lastWorkingIdx;
    out.cause = g->cause ? g->cause : STALL_CAUSE_NET;
    out.reason = "Switched stream failed; rolling back to last working source";
    g->activeSwitchIdx = -1;
    return out;
  }

  /* 1. Exclude manual pause, active user seek, initial load, and live/trailer */
  if (s->manualPaused || s->seeking || s->initialLoading || s->liveOrTrailer) {
    g->stallSince = 0;
    return out;
  }
  if (!s->buffering) {
    if (s->playing && g->stallSince > 0 && (s->nowSec - g->stallSince) >= 0.5) {
      /* Recovered cleanly on current source */
      g->stallSince = 0;
    } else if (s->playing) {
      g->stallSince = 0;
    }
    return out;
  }

  if (g->stallSince <= 0) g->stallSince = s->nowSec;
  double stalledFor = s->nowSec - g->stallSince;
  if (stalledFor < 3.0) return out;

  /* Distinguish network starvation vs decode bottleneck */
  int isDecode = (s->requiredBps > 0 && s->netBps > s->requiredBps * 1.25 &&
                  s->bufferAheadBytes >= (2LL << 20));
  g->cause = isDecode ? STALL_CAUSE_DECODE : STALL_CAUSE_NET;
  out.cause = g->cause;

  /* Step 1: pause background tasks, reconnect / enlarge buffer */
  if (!g->step1Tried) {
    g->step1Tried = 1;
    g->recoverAt = s->nowSec;
    out.action = STALL_ACT_STEP1_RECOVER;
    out.reason = isDecode ? "Decoder stall detected; pausing background tasks"
                          : "Slow network detected; recovering connection & pausing background";
    return out;
  }

  /* Wait for Step 1 recovery window before switching streams */
  if (s->nowSec - g->recoverAt < 5.0) return out;
  if (g->autoSwitches >= g->maxSwitches) {
    if (!g->exhausted) {
      g->exhausted = 1;
      out.action = STALL_ACT_EXHAUSTED;
      out.reason = "Max automatic switches reached on current connection";
    }
    return out;
  }
  if (g->lastSwitchAt > 0 && (s->nowSec - g->lastSwitchAt) < g->cooldownSec) return out;

  /* Step 2: Lighter stream with SAME resolution & SAME verified cut */
  if (!isDecode && s->curResHeight > 0) {
    int prompt = 0;
    int candIdx = pick_lighter(g, s, cands, nCands, s->curResHeight, s->curResHeight, &prompt);
    if (candIdx >= 0) {
      if (prompt) {
        sg_mark_tried(g, candIdx);
        g->lastSwitchAt = s->nowSec;
        out.action = STALL_ACT_STEP3_PROMPT;
        out.targetIdx = candIdx;
        out.reason = "Lighter same-resolution source found but cut match unverified; prompt user";
        return out;
      }
      g->activeSwitchIdx = candIdx;
      g->switchedAt = s->nowSec;
      g->lastSwitchAt = s->nowSec;
      g->autoSwitches++;
      g->stallSince = 0;
      g->step1Tried = 0;
      sg_mark_tried(g, candIdx);
      out.action = STALL_ACT_STEP2_LIGHTER_SAME;
      out.targetIdx = candIdx;
      out.reason = "Switching to lighter source at same resolution";
      return out;
    }
  }

  /* Step 3: Step down resolution cleanly (e.g. 2160 -> 1080 -> 720) */
  if (s->curResHeight > 480) {
    int prompt = 0;
    int candIdx = pick_lighter(g, s, cands, nCands, 480, s->curResHeight - 1, &prompt);
    if (candIdx >= 0) {
      if (prompt) {
        sg_mark_tried(g, candIdx);
        g->lastSwitchAt = s->nowSec;
        out.action = STALL_ACT_STEP3_PROMPT;
        out.targetIdx = candIdx;
        out.reason = "Lower resolution source has unverified scene cut; ask user before switching";
        return out;
      }
      g->activeSwitchIdx = candIdx;
      g->switchedAt = s->nowSec;
      g->lastSwitchAt = s->nowSec;
      g->autoSwitches++;
      g->stallSince = 0;
      g->step1Tried = 0;
      sg_mark_tried(g, candIdx);
      out.action = STALL_ACT_STEP3_LOWER_RES;
      out.targetIdx = candIdx;
      out.reason = "Lowering resolution while preserving position, audio & subtitles";
      return out;
    }
  }

  if (!g->exhausted) {
    g->exhausted = 1;
    out.action = STALL_ACT_EXHAUSTED;
    out.reason = "No safer compatible source available for current network/TV";
  }
  return out;
}
