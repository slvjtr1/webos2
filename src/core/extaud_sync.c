#include "core/extaud_sync.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define COARSE_DECIM      5       /* 100 Hz -> 20 Hz (50 ms hop) */
#define MIN_OVERLAP_BINS  600     /* >= 6.0 s of overlap required for alignment */
#define MIN_PEAK_SEP_BINS 100     /* >= 1.0 s separation for second-best peak */
#define MIN_ENV_STD       0.08    /* reject silence / flat tones */
#define MIN_ACCEPT_SCORE  0.42    /* minimum combined NCC score */
#define MIN_ACCEPT_MARGIN 0.12    /* best must beat second-best peak by this margin... */
#define MIN_ACCEPT_Z      5.0     /* ...OR beat the lag distribution by this z-score */
#define BOUNDARY_GUARD_S  0.20    /* peak pinned against +-maxOffset boundary is suspect */

#define SERVO_TAU_S       2.0     /* EMA time constant to smooth TV currentTime jitter */
#define SERVO_DEADBAND_S  0.025   /* 25 ms deadband: zero pitch wobble during normal lock */
#define SERVO_RESEEK_S    0.35    /* sustained error threshold for soft re-seek */
#define SERVO_RESEEK_HOLD 1.0     /* must persist >= 1.0 s before re-seeking */
#define SERVO_COOLDOWN_S  4.0     /* minimum seconds between automatic re-seeks */
#define SERVO_JUMP_S      0.60    /* instantaneous video time jump -> immediate seek */
#define SERVO_MAX_TRIM    0.006   /* max +-0.6% rate trim (inaudible) */
#define SERVO_SLEW_PER_S  0.008   /* max trim slew rate per second */

static int env_reserve(EaEnv *e, int need) {
  if (need <= e->cap) return 1;
  int nc = e->cap ? e->cap * 2 : 1024;
  while (nc < need) nc *= 2;
  float *nr = realloc(e->rms, (size_t)nc * sizeof *nr);
  if (!nr) return 0;
  e->rms = nr;
  float *no = realloc(e->onset, (size_t)nc * sizeof *no);
  if (!no) return 0;
  e->onset = no;
  e->cap = nc;
  return 1;
}

static int env_push_hop(EaEnv *e) {
  if (e->accCnt <= 0) return 1;
  double rms = sqrt(e->accSq / (double)e->accCnt);
  /* Log compression keeps whispers and loud sound effects both informative. */
  double lrms = log10(rms + 1e-4);
  double onset = 0.0;
  if (e->hasPrev) {
    double d = lrms - e->prevRms;
    if (d > 0.0) onset = d;
  } else {
    e->hasPrev = 1;
  }
  e->prevRms = lrms;
  e->accSq = 0.0;
  e->accCnt = 0;
  if (!env_reserve(e, e->n + 1)) return 0;
  e->rms[e->n] = (float)lrms;
  e->onset[e->n] = (float)onset;
  e->n++;
  return 1;
}

int ea_env_init(EaEnv *e, int sampleRate, double startSec, int expectedSec) {
  memset(e, 0, sizeof *e);
  if (sampleRate < 8000 || sampleRate > 192000) return 0;
  e->sampleRate = sampleRate;
  e->hopSamples = sampleRate / EA_ENV_HZ;
  if (e->hopSamples < 1) e->hopSamples = 1;
  e->startSec = startSec;
  e->streamPts = startSec;
  int cap = expectedSec > 0 ? expectedSec * EA_ENV_HZ + 64 : 2048;
  return env_reserve(e, cap);
}

void ea_env_free(EaEnv *e) {
  if (!e) return;
  free(e->rms);
  free(e->onset);
  memset(e, 0, sizeof *e);
}

int ea_env_feed_s16_stereo(EaEnv *e, const int16_t *pcm, int frames) {
  if (!e || !pcm || frames <= 0 || e->hopSamples <= 0) return 1;
  const double inv = 1.0 / 65536.0; /* (L + R) * 0.5 / 32768 */
  for (int i = 0; i < frames; i++) {
    double m = ((double)pcm[2 * i] + (double)pcm[2 * i + 1]) * inv;
    e->accSq += m * m;
    e->accCnt++;
    if (e->accCnt >= e->hopSamples) {
      if (!env_push_hop(e)) return 0;
    }
  }
  return 1;
}

int ea_env_feed_f32_mono(EaEnv *e, const float *pcm, int frames) {
  if (!e || !pcm || frames <= 0 || e->hopSamples <= 0) return 1;
  for (int i = 0; i < frames; i++) {
    double m = (double)pcm[i];
    e->accSq += m * m;
    e->accCnt++;
    if (e->accCnt >= e->hopSamples) {
      if (!env_push_hop(e)) return 0;
    }
  }
  return 1;
}

int ea_env_flush(EaEnv *e) {
  if (!e) return 0;
  if (e->accCnt >= e->hopSamples / 2) return env_push_hop(e);
  e->accSq = 0.0;
  e->accCnt = 0;
  return 1;
}

static void stats_f(const float *x, int n, double *mean, double *std) {
  if (n <= 0) { *mean = 0; *std = 0; return; }
  double s = 0, s2 = 0;
  for (int i = 0; i < n; i++) { double v = x[i]; s += v; s2 += v * v; }
  double m = s / n;
  double var = s2 / n - m * m;
  *mean = m;
  *std = var > 1e-12 ? sqrt(var) : 0.0;
}

/* Normalized cross-correlation between ref[0..nR) and ext shifted by lag bins (ext[i + lag] aligns with ref[i]). */
static double ncc_pair(const float *rR, const float *rO, int nR,
                       const float *eR, const float *eO, int nE,
                       int lag, int *outOverlap) {
  int i0 = lag < 0 ? -lag : 0;
  int i1 = nR;
  if (nE - lag < i1) i1 = nE - lag;
  int cnt = i1 - i0;
  if (outOverlap) *outOverlap = cnt;
  if (cnt < MIN_OVERLAP_BINS) return -1.0;

  double sr = 0, se = 0, so = 0, sfo = 0;
  for (int i = i0; i < i1; i++) {
    int j = i + lag;
    sr += rR[i]; se += eR[j];
    so += rO[i]; sfo += eO[j];
  }
  double mr = sr / cnt, me = se / cnt;
  double mo = so / cnt, mfo = sfo / cnt;

  double numR = 0, denRR = 0, denEE = 0;
  double numO = 0, denOO = 0, denFF = 0;
  for (int i = i0; i < i1; i++) {
    int j = i + lag;
    double ar = rR[i] - mr, ae = eR[j] - me;
    numR += ar * ae; denRR += ar * ar; denEE += ae * ae;
    double ao = rO[i] - mo, af = eO[j] - mfo;
    numO += ao * af; denOO += ao * ao; denFF += af * af;
  }
  double cR = (denRR > 1e-9 && denEE > 1e-9) ? numR / sqrt(denRR * denEE) : 0.0;
  double cO = (denOO > 1e-9 && denFF > 1e-9) ? numO / sqrt(denOO * denFF) : 0.0;
  /* Clamp negative correlations to 0 when blending so an anti-correlated RMS can't mask a bad match. */
  if (cR < 0) cR = 0;
  if (cO < 0) cO = 0;
  /* Onset flux is sharper for dialogue/music hits; log-RMS stabilizes slow ambient transitions. */
  return 0.45 * cR + 0.55 * cO;
}

static double ncc_coarse(const float *rR, const float *rO, int nR,
                         const float *eR, const float *eO, int nE,
                         int lag, int minOv) {
  int i0 = lag < 0 ? -lag : 0;
  int i1 = nR;
  if (nE - lag < i1) i1 = nE - lag;
  int cnt = i1 - i0;
  if (cnt < minOv) return -1.0;

  double sr = 0, se = 0, so = 0, sfo = 0;
  for (int i = i0; i < i1; i++) {
    int j = i + lag;
    sr += rR[i]; se += eR[j];
    so += rO[i]; sfo += eO[j];
  }
  double mr = sr / cnt, me = se / cnt;
  double mo = so / cnt, mfo = sfo / cnt;
  double numR = 0, denRR = 0, denEE = 0;
  double numO = 0, denOO = 0, denFF = 0;
  for (int i = i0; i < i1; i++) {
    int j = i + lag;
    double ar = rR[i] - mr, ae = eR[j] - me;
    numR += ar * ae; denRR += ar * ar; denEE += ae * ae;
    double ao = rO[i] - mo, af = eO[j] - mfo;
    numO += ao * af; denOO += ao * ao; denFF += af * af;
  }
  double cR = (denRR > 1e-9 && denEE > 1e-9) ? numR / sqrt(denRR * denEE) : 0.0;
  double cO = (denOO > 1e-9 && denFF > 1e-9) ? numO / sqrt(denOO * denFF) : 0.0;
  if (cR < 0) cR = 0;
  if (cO < 0) cO = 0;
  return 0.45 * cR + 0.55 * cO;
}

static int decim_env(const float *src, int n, int factor, float *dst) {
  int m = n / factor;
  for (int i = 0; i < m; i++) {
    double s = 0;
    for (int k = 0; k < factor; k++) s += src[i * factor + k];
    dst[i] = (float)(s / factor);
  }
  return m;
}

static EaAlignResult align_impl(const EaEnv *ref, const EaEnv *ext, double centerOffSec, double halfWinSec, int isWide) {
  EaAlignResult res;
  memset(&res, 0, sizeof res);
  res.method = EA_ALIGN_AUDIO_NCC;
  res.anchorVidSec = ref ? ref->startSec + 0.5 * ref->n / EA_ENV_HZ : 0;

  if (!ref || !ext || ref->n < MIN_OVERLAP_BINS || ext->n < MIN_OVERLAP_BINS) {
    res.status = EA_SYNC_BAD_INPUT;
    return res;
  }
  if (halfWinSec <= 0) { res.status = EA_SYNC_BAD_INPUT; return res; }
  if (isWide && halfWinSec > EA_MAX_OFFSET_S) halfWinSec = EA_MAX_OFFSET_S;

  double rMean, rStd, eMean, eStd;
  stats_f(ref->rms, ref->n, &rMean, &rStd);
  stats_f(ext->rms, ext->n, &eMean, &eStd);
  if (rStd < MIN_ENV_STD || eStd < MIN_ENV_STD) {
    res.status = EA_SYNC_SILENCE;
    return res;
  }

  /* Offset relationship:
     ext_time = vid_time + off
     ref[i] is at vid_time = ref->startSec + i / HZ
     ext[j] is at ext_time = ext->startSec + j / HZ
     So j - i = lag = (off + ref->startSec - ext->startSec) * HZ. */
  double baseDiff = ref->startSec - ext->startSec;
  int lagCenter = (int)llround((centerOffSec + baseDiff) * EA_ENV_HZ);
  int lagHalf = (int)llround(halfWinSec * EA_ENV_HZ);
  int lagMin = lagCenter - lagHalf;
  int lagMax = lagCenter + lagHalf;

  /* Also clamp to lags that have at least MIN_OVERLAP_BINS of overlap. */
  int feasibleMin = MIN_OVERLAP_BINS - ref->n;
  int feasibleMax = ext->n - MIN_OVERLAP_BINS;
  if (lagMin < feasibleMin) lagMin = feasibleMin;
  if (lagMax > feasibleMax) lagMax = feasibleMax;
  if (lagMin > lagMax) {
    res.status = EA_SYNC_OUT_OF_RANGE;
    return res;
  }

  /* Coarse search at 20 Hz to cover +-30 s in < 2 ms even on a Cortex-A9. */
  int cNR = ref->n / COARSE_DECIM, cNE = ext->n / COARSE_DECIM;
  int cMin = lagMin / COARSE_DECIM, cMax = lagMax / COARSE_DECIM;
  if (cMax < cMin) { res.status = EA_SYNC_BAD_INPUT; return res; }
  int nCoarse = cMax - cMin + 1;
  float *crR = malloc((size_t)cNR * sizeof(float));
  float *crO = malloc((size_t)cNR * sizeof(float));
  float *ceR = malloc((size_t)cNE * sizeof(float));
  float *ceO = malloc((size_t)cNE * sizeof(float));
  double *cScores = malloc((size_t)nCoarse * sizeof(double));
  if (!crR || !crO || !ceR || !ceO || !cScores) {
    free(crR); free(crO); free(ceR); free(ceO); free(cScores);
    res.status = EA_SYNC_BAD_INPUT;
    return res;
  }
  decim_env(ref->rms, ref->n, COARSE_DECIM, crR);
  decim_env(ref->onset, ref->n, COARSE_DECIM, crO);
  decim_env(ext->rms, ext->n, COARSE_DECIM, ceR);
  decim_env(ext->onset, ext->n, COARSE_DECIM, ceO);

  int cMinOv = MIN_OVERLAP_BINS / COARSE_DECIM;
  double sumS = 0, sumS2 = 0; int cntS = 0;
  for (int i = 0; i < nCoarse; i++) {
    double s = ncc_coarse(crR, crO, cNR, ceR, ceO, cNE, cMin + i, cMinOv);
    cScores[i] = s;
    if (s >= 0) { sumS += s; sumS2 += s * s; cntS++; }
  }
  double meanS = cntS > 0 ? sumS / cntS : 0;
  double varS = cntS > 0 ? sumS2 / cntS - meanS * meanS : 0;
  double stdS = varS > 1e-8 ? sqrt(varS) : 0.05;

  /* Collect up to 8 distinct local maxima separated by >= 1.0 s for fine 100 Hz refinement. */
  enum { NCAND = 8 };
  int candLag[NCAND]; double candScore[NCAND]; int ncand = 0;
  int sepCoarse = MIN_PEAK_SEP_BINS / COARSE_DECIM;
  for (int k = 0; k < NCAND; k++) {
    int bi = -1; double bs = -1;
    for (int i = 0; i < nCoarse; i++) {
      if (cScores[i] < 0) continue;
      int tooClose = 0;
      for (int c = 0; c < ncand; c++) {
        if (abs((cMin + i) - candLag[c]) < sepCoarse) { tooClose = 1; break; }
      }
      if (!tooClose && cScores[i] > bs) { bs = cScores[i]; bi = i; }
    }
    if (bi < 0) break;
    candLag[ncand] = cMin + bi;
    candScore[ncand] = bs;
    ncand++;
  }
  free(crR); free(crO); free(ceR); free(ceO); free(cScores);

  if (ncand == 0) {
    res.status = EA_SYNC_LOW_CONF;
    return res;
  }

  /* Fine pass at full 100 Hz (+-0.5 s around each coarse candidate). */
  int bestLag = candLag[0] * COARSE_DECIM;
  double bestScore = -1.0, secondScore = 0.0;
  double bestFineFrac = 0.0;
  int fineSpan = 50; /* +-500 ms */
  int fLag[NCAND]; double fScore[NCAND]; int nf = 0;
  for (int c = 0; c < ncand; c++) {
    int cl = candLag[c] * COARSE_DECIM;
    int lo = cl - fineSpan, hi = cl + fineSpan;
    if (lo < lagMin) lo = lagMin;
    if (hi > lagMax) hi = lagMax;
    int bl = cl; double bs = -1;
    for (int l = lo; l <= hi; l++) {
      int ov = 0;
      double s = ncc_pair(ref->rms, ref->onset, ref->n, ext->rms, ext->onset, ext->n, l, &ov);
      if (s > bs) { bs = s; bl = l; }
    }
    if (bs >= 0) { fLag[nf] = bl; fScore[nf] = bs; nf++; }
    if (bs > bestScore) { bestScore = bs; bestLag = bl; }
  }
  (void)candScore;

  /* Sub-bin parabolic interpolation around bestLag for ~3 ms precision. */
  if (bestLag > lagMin && bestLag < lagMax) {
    int ov = 0;
    double y0 = ncc_pair(ref->rms, ref->onset, ref->n, ext->rms, ext->onset, ext->n, bestLag - 1, &ov);
    double y1 = bestScore;
    double y2 = ncc_pair(ref->rms, ref->onset, ref->n, ext->rms, ext->onset, ext->n, bestLag + 1, &ov);
    double denom = y0 - 2.0 * y1 + y2;
    if (fabs(denom) > 1e-6 && y0 >= 0 && y2 >= 0) {
      double delta = 0.5 * (y0 - y2) / denom;
      if (delta > -0.5 && delta < 0.5) bestFineFrac = delta;
    }
  }

  for (int i = 0; i < nf; i++) {
    if (abs(fLag[i] - bestLag) >= MIN_PEAK_SEP_BINS && fScore[i] > secondScore) {
      secondScore = fScore[i];
    }
  }

  double exactLag = (double)bestLag + bestFineFrac;
  double off = exactLag / EA_ENV_HZ - baseDiff;
  double z = (bestScore - meanS) / stdS;
  double margin = bestScore - secondScore;

  res.offsetSec = off;
  res.score = (float)bestScore;
  res.secondScore = (float)secondScore;
  res.zScore = (float)z;

  /* Calibrate confidence in [0..1]. */
  double cScore = (bestScore - 0.25) / 0.55;
  double cMargin = margin / 0.25;
  if (cScore < 0) cScore = 0; if (cScore > 1) cScore = 1;
  if (cMargin < 0) cMargin = 0; if (cMargin > 1) cMargin = 1;
  res.confidence = (float)(0.55 * cScore + 0.45 * cMargin);

  /* Check strict acceptance criteria. */
  if (isWide && fabs(off) > EA_MAX_OFFSET_S) {
    res.status = EA_SYNC_OUT_OF_RANGE;
    return res;
  }
  /* Reject if peak sits jammed hard against the search boundary and isn't overwhelmingly strong. */
  if (isWide && fabs(off) >= halfWinSec - BOUNDARY_GUARD_S && (bestScore < 0.72 || margin < 0.20)) {
    res.status = EA_SYNC_OUT_OF_RANGE;
    return res;
  }
  /* For narrow drift checks, allow slightly lower z-score because fewer lags are searched. */
  int marginOk = isWide ? (margin >= MIN_ACCEPT_MARGIN || (z >= MIN_ACCEPT_Z && margin >= 0.08))
                        : (margin >= 0.08 || bestScore >= 0.60);
  if (bestScore < MIN_ACCEPT_SCORE || !marginOk) {
    res.status = EA_SYNC_LOW_CONF;
    return res;
  }
  res.status = EA_SYNC_OK;
  return res;
}

EaAlignResult ea_align_envelopes(const EaEnv *ref, const EaEnv *ext, double maxOffsetSec) {
  double lim = maxOffsetSec > 0 ? maxOffsetSec : EA_MAX_OFFSET_S;
  if (lim > EA_MAX_OFFSET_S) lim = EA_MAX_OFFSET_S;
  return align_impl(ref, ext, 0.0, lim, 1);
}

EaAlignResult ea_align_envelopes_near(const EaEnv *ref, const EaEnv *ext, double expectedOffsetSec, double searchHalfSec) {
  double hw = searchHalfSec > 0 ? searchHalfSec : 3.0;
  return align_impl(ref, ext, expectedOffsetSec, hw, 0);
}

/* Chapter interval matching fallback when reference audio cannot be read (e.g. HLS/live). */
EaAlignResult ea_align_chapters(const double *vidChaps, int nVid, const double *extChaps, int nExt, double maxOffsetSec) {
  EaAlignResult res;
  memset(&res, 0, sizeof res);
  res.method = EA_ALIGN_CHAPTERS;
  double lim = maxOffsetSec > 0 ? maxOffsetSec : EA_MAX_OFFSET_S;
  if (lim > EA_MAX_OFFSET_S) lim = EA_MAX_OFFSET_S;

  if (!vidChaps || !extChaps || nVid < 3 || nExt < 3) {
    res.status = EA_SYNC_BAD_INPUT;
    return res;
  }

  /* Vote for candidate shifts d = ext[j] - vid[i] for chapters beyond 0 (chapter 0 is always 0.0). */
  enum { MAX_VOTES = 512 };
  double votes[MAX_VOTES];
  int nv = 0;
  for (int i = 0; i < nVid && i < EA_MAX_CHAPS; i++) {
    if (vidChaps[i] < 1.0) continue;
    for (int j = 0; j < nExt && j < EA_MAX_CHAPS; j++) {
      if (extChaps[j] < 1.0) continue;
      double d = extChaps[j] - vidChaps[i];
      if (fabs(d) <= lim && nv < MAX_VOTES) votes[nv++] = d;
    }
  }
  if (nv < 2) { res.status = EA_SYNC_LOW_CONF; return res; }

  int bestCnt = 0, secondCnt = 0;
  double bestOff = 0;
  for (int i = 0; i < nv; i++) {
    double c = votes[i], sum = 0; int cnt = 0;
    for (int j = 0; j < nv; j++) {
      if (fabs(votes[j] - c) <= 0.6) { sum += votes[j]; cnt++; }
    }
    if (cnt > bestCnt) { bestCnt = cnt; bestOff = sum / cnt; }
  }
  for (int i = 0; i < nv; i++) {
    if (fabs(votes[i] - bestOff) <= 1.2) continue;
    int cnt = 0;
    for (int j = 0; j < nv; j++) if (fabs(votes[j] - votes[i]) <= 0.6) cnt++;
    if (cnt > secondCnt) secondCnt = cnt;
  }

  int denom = nVid - 1 < nExt - 1 ? nVid - 1 : nExt - 1;
  if (denom < 2) denom = 2;
  double ratio = (double)bestCnt / (double)denom;
  res.offsetSec = bestOff;
  res.score = (float)(ratio > 1.0 ? 1.0 : ratio);
  res.secondScore = (float)((double)secondCnt / (double)denom);
  res.confidence = (float)(bestCnt >= 3 ? (0.5 + 0.5 * ratio) : 0.0);

  if (bestCnt < 3 || ratio < 0.6 || (secondCnt > 0 && bestCnt < secondCnt * 2)) {
    res.status = EA_SYNC_LOW_CONF;
    return res;
  }
  res.status = EA_SYNC_OK;
  return res;
}

int ea_fps_ratio_hint(double fpsVid, double fpsExt, double durVid, double durExt, double *outDriftRate) {
  if (outDriftRate) *outDriftRate = 0.0;
  if (fpsVid < 15 || fpsExt < 15 || fpsVid > 120 || fpsExt > 120) return 0;
  double ratio = fpsVid / fpsExt;
  if (fabs(ratio - 1.0) < 0.0005) return 0; /* effectively identical frame rates */

  static const double KNOWN[] = {
    25.0 / 23.976023976, 23.976023976 / 25.0,
    24.0 / 23.976023976, 23.976023976 / 24.0,
    25.0 / 24.0,         24.0 / 25.0,
    30.0 / 29.970029970, 29.970029970 / 30.0
  };
  int matched = 0;
  double bestK = ratio;
  for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++) {
    if (fabs(ratio - KNOWN[i]) < 0.002) { matched = 1; bestK = KNOWN[i]; break; }
  }
  if (!matched) return 0;

  /* Must be corroborated by container durations when both are known (> 60 s). */
  if (durVid > 60 && durExt > 60) {
    /* ext duration is scaled by vid/ext FPS ratio when same cut is PAL/NTSC sped up. */
    double durRatio = durExt / durVid;
    if (fabs(durRatio - bestK) > 0.005) return 0;
  } else {
    return 0; /* never guess a speedup without duration corroboration */
  }
  if (outDriftRate) *outDriftRate = bestK - 1.0;
  return 1;
}

EaDriftResult ea_drift_analyze(const EaAnchor *a, const EaAnchor *b) {
  EaDriftResult r;
  memset(&r, 0, sizeof r);
  r.kind = EA_MODEL_FIXED;
  if (!a || !b) return r;
  double span = b->vidSec - a->vidSec;
  double delta = b->offsetSec - a->offsetSec;
  r.deltaSec = delta;
  r.baseOffset = a->offsetSec;

  if (fabs(span) < 15.0) {
    /* Too close to estimate slope safely; compute confidence-weighted average offset. */
    double wa = a->confidence > 0.01 ? a->confidence : 0.01;
    double wb = b->confidence > 0.01 ? b->confidence : 0.01;
    r.baseOffset = (a->offsetSec * wa + b->offsetSec * wb) / (wa + wb);
    r.driftRate = 0.0;
    return r;
  }

  if (fabs(delta) < EA_MIN_DRIFT_ERR) {
    double wa = a->confidence > 0.01 ? a->confidence : 0.01;
    double wb = b->confidence > 0.01 ? b->confidence : 0.01;
    r.baseOffset = (a->offsetSec * wa + b->offsetSec * wb) / (wa + wb);
    r.driftRate = 0.0;
    r.kind = EA_MODEL_FIXED;
    return r;
  }

  double slope = delta / span;
  if (fabs(slope) > EA_MAX_DRIFT) {
    /* Too large to be uniform drift — likely a structural cut / commercial / scene difference. */
    r.kind = EA_MODEL_CUT_MISMATCH;
    r.baseOffset = b->offsetSec;
    r.driftRate = 0.0;
    return r;
  }

  r.kind = EA_MODEL_DRIFT;
  r.baseOffset = a->offsetSec;
  r.driftRate = slope;
  return r;
}

double ea_timeline_map(const EaTimeline *tl, double vidSec) {
  if (!tl) return vidSec;
  double t = tl->anchorExt + (vidSec - tl->anchorVid) * (1.0 + tl->driftRate) + tl->manualOffset;
  return t < 0 ? 0 : t;
}

void ea_timeline_apply_drift(EaTimeline *tl, const EaAnchor *a, const EaDriftResult *dr) {
  if (!tl || !a || !dr) return;
  if (dr->kind == EA_MODEL_CUT_MISMATCH) {
    tl->kind = EA_MODEL_CUT_MISMATCH;
    return;
  }
  tl->anchorVid = a->vidSec;
  tl->anchorExt = a->vidSec + dr->baseOffset;
  tl->driftRate = dr->driftRate;
  tl->kind = dr->kind;
  tl->anchorCount++;
}

void ea_servo_reset(EaServo *s, double nowSec) {
  if (!s) return;
  memset(s, 0, sizeof *s);
  s->rateAdj = 1.0;
  s->lastReseek = nowSec;
}

EaServoAction ea_servo_update(EaServo *s, double nowSec, double dtSec, double vidSec, double targetExtSec,
                              double playedExtSec, int settling, double *outRateAdj) {
  if (outRateAdj) *outRateAdj = s ? s->rateAdj : 1.0;
  if (!s || dtSec <= 0) return EA_SERVO_HOLD;
  if (dtSec > 1.0) dtSec = 1.0;

  if (settling) {
    s->emaInit = 0;
    s->largeSince = 0;
    s->haveLastVid = 0;
    return EA_SERVO_HOLD;
  }

  /* Detect user seek / abrupt timeline discontinuity. */
  if (s->haveLastVid && fabs(vidSec - s->lastVidTime) > SERVO_JUMP_S + 2.0 * dtSec) {
    s->lastVidTime = vidSec;
    s->emaInit = 0;
    s->largeSince = 0;
    s->integral = 0;
    s->rateAdj = 1.0;
    s->lastReseek = nowSec;
    if (outRateAdj) *outRateAdj = 1.0;
    return EA_SERVO_RESEEK;
  }
  s->lastVidTime = vidSec;
  s->haveLastVid = 1;

  double rawErr = targetExtSec - playedExtSec;
  if (!s->emaInit) {
    /* Start smoothed error from 0 so a single jittery TV report on lock/resume never kicks the rate. */
    s->errSmooth = 0.0;
    s->emaInit = 1;
  }
  /* First-order low-pass filter strips 100-250 ms TV currentTime report jitter. */
  double alpha = dtSec / (SERVO_TAU_S + dtSec);
  s->errSmooth += alpha * (rawErr - s->errSmooth);

  /* Large sustained discrepancy -> soft re-seek with cooldown. */
  if (fabs(s->errSmooth) >= SERVO_RESEEK_S) {
    if (s->largeSince <= 0) s->largeSince = nowSec;
    if (nowSec - s->largeSince >= SERVO_RESEEK_HOLD && nowSec - s->lastReseek >= SERVO_COOLDOWN_S) {
      s->emaInit = 0;
      s->largeSince = 0;
      s->integral = 0;
      s->rateAdj = 1.0;
      s->lastReseek = nowSec;
      if (outRateAdj) *outRateAdj = 1.0;
      return EA_SERVO_RESEEK;
    }
  } else {
    s->largeSince = 0;
  }

  /* Compute target multiplicative rate trim inside +-0.6%. */
  double want = 1.0;
  if (fabs(s->errSmooth) > SERVO_DEADBAND_S) {
    /* Small PI controller: gentle slope absorbs drift over ~15-30 s with no audible warble. */
    double sign = s->errSmooth > 0 ? 1.0 : -1.0;
    double excess = fabs(s->errSmooth) - SERVO_DEADBAND_S;
    s->integral += s->errSmooth * dtSec * 0.0005;
    if (s->integral > 0.002) s->integral = 0.002;
    if (s->integral < -0.002) s->integral = -0.002;
    double trim = sign * (excess * 0.025) + s->integral;
    if (trim > SERVO_MAX_TRIM) trim = SERVO_MAX_TRIM;
    if (trim < -SERVO_MAX_TRIM) trim = -SERVO_MAX_TRIM;
    want = 1.0 + trim;
  } else {
    /* Decay integral gently inside deadband while retaining steady-state crystal trim. */
    want = 1.0 + s->integral;
  }

  /* Slew-limit rate changes so adjustments are never abrupt. */
  double maxStep = SERVO_SLEW_PER_S * dtSec;
  double diff = want - s->rateAdj;
  if (diff > maxStep) diff = maxStep;
  if (diff < -maxStep) diff = -maxStep;
  s->rateAdj += diff;
  if (s->rateAdj > 1.0 + SERVO_MAX_TRIM) s->rateAdj = 1.0 + SERVO_MAX_TRIM;
  if (s->rateAdj < 1.0 - SERVO_MAX_TRIM) s->rateAdj = 1.0 - SERVO_MAX_TRIM;

  if (outRateAdj) *outRateAdj = s->rateAdj;
  return fabs(s->rateAdj - 1.0) > 0.0001 ? EA_SERVO_ADJUST : EA_SERVO_HOLD;
}

const char *ea_sync_status_str(EaSyncStatus st) {
  switch (st) {
    case EA_SYNC_OK:           return "ok";
    case EA_SYNC_LOW_CONF:     return "low confidence";
    case EA_SYNC_OUT_OF_RANGE: return "offset exceeds +-30 s";
    case EA_SYNC_SILENCE:      return "audio too quiet to align";
    default:                   return "invalid input";
  }
}
