/* "Play the best stream automatically" (autoBest): what this TV can show and decode (asked once, kept as
   tvCaps2), how fast the line is (sampled at startup when stale, kept as netMbps), one score
   per stream read from its own text, and the wait for the addons before the pick. Results come back on the
   main thread from best_tick(). */
#ifndef SB_BEST_H
#define SB_BEST_H
#include "core/stremio.h"

/* ---- what the TV can show and decode ---- */
typedef struct { int maxRes, hdr, dv, av1, dts, truehd; } TvCaps;   /* dts: 1 only once this TV was seen playing DTS */
const TvCaps *best_caps(void);         /* the kept answer, or NULL when never asked */
/* what playback taught about this TV, kept for good in tvCaps2: "dts" (its decoder plays DTS: an error 200 on a
   DTS track says no, a DTS track playing 3 s without one says yes), "hlsHevcOk" (HEVC inside the local HLS
   stream plays), "dv81Hls" (a profile 7 picture converted to 8.1 shows as Dolby Vision, not HDR10), "dv5Hls" (a profile 5 picture from
   the local stream shows as Dolby Vision). -1 while not known */
int  best_learned(const char *what);
void best_learn(const char *what, int yes);
/* formats this TV refused, taught by playback: a refusal is put down to the one format the stream names that is the
   likeliest cause; from the second refusal (two streams) that format is avoided, as if the TV had said it can't; one
   that then plays is forgiven. Kept beside the TV's answers (tvCaps2: refAv1 ...), across restarts */
enum { FMT_AV1 = 1, FMT_HEVC10 = 2, FMT_DV = 4, FMT_4K = 8, FMT_HDR = 16 };
int  best_fmt_of(const char *label);    /* the formats a stream's name and file name say it is */
int  best_fmt_blame(const char *label); /* the one its refusal is put down to (0: it names none) */
void best_fmt_refused(int fmt);
void best_fmt_played(int fmts);         /* these played: their refusals forgotten */
int  best_fmt_avoided(int fmt);
const char *best_fmt_word(int fmt);     /* "AV1", "HEVC 10-bit"... (for the log) */
int  best_tv_lacks_dts(void); /* (#43) an LG set of 2025 or later (webOS 25+, its model's year known): no DTS decoder, though it plays the picture without a word */
int  best_dts_mode(void);   /* Settings > Audio > DTS sound: 0 auto, 1 convert, 2 off (the TV plays it) */
/* asks once (two luna calls on a worker, then kept); cb on the main thread, at once when already known */
void best_caps_probe(void (*cb)(const TvCaps *c, void *ud), void *ud);

/* ---- the line ---- */
void best_ctx(void);
void best_startup(void);
void best_playback_start(void);
unsigned best_revision(void);
int best_runtime(const cJSON *meta); /* 0 when missing, never an estimate */
void best_tv_configs(char *snd, size_t sc, char *pic, size_t pc); /* the TV's model configs on sound and on picture, as it lists them ("?" none to say) */                    /* "[ctx] tv": the TV's abilities and lessons, for the reports (on a change) */
double best_net_mbps(void);            /* the last measured speed, 0 = never measured */
int  best_speed_busy(void);
double best_speed_live(void);          /* the running test's speed so far in Mbps (0 before it has one) */
double best_speed_since(void);         /* seconds since the running test began (-1 when none runs) */
/* three parallel downloads for about 7 s on workers; cb(ok, mbps) on the main thread. Does nothing (and never
   calls cb) while a test runs, as the helper's endpoint did */
void best_speed_run(void (*cb)(int ok, double mbps, void *ud), void *ud);
void best_speed_cancel(void);          /* stops the downloads; cb is not called */
void best_pause_probes(int pause);     /* pause background probes/speed tests when active video buffers */
void best_record_outcome(const char *addonOrUrl, int ok, int netStalls, int userPauseOrGlobalOffline);
int  best_provider_unstable(const char *addonOrUrl, char *reasonOut, size_t cap);

int  best_on(void);                    /* the setting */
int  best_max_quality(void);           /* true max 4K priority (no silent bitrate/panel downgrades) */
int  best_clean_source(void);          /* prefer clean high-bitrate sources without micro-encode grain/noise */

/* ---- the score (pure: no state, unit-testable) ---- */
typedef struct { const Stream *s; double sc, need, cap; int mute, nodec, knownSize; char sum[192]; } BestRate;   /* mute: its text names only DTS / TrueHD and this TV can't decode it (converted: a soft preference); nodec: its picture won't decode here (AV1 without the decoder): left out while anything else can play */
/* 0 = the stream is left out (a cam, an uncached debrid file, a thin swarm, above the panel) */
int  best_rate(const Stream *s, const TvCaps *c, double mbps, double durMin, BestRate *out);
/* the pick among n streams: the panel's own resolution first, then lower ones, each only among streams the line
   carries, and in each the ones whose sound plays here before the DTS / TrueHD-only ones; NULL when nothing is left. c NULL = the kept caps (or a 1080p panel), mbps < 0 = the measured speed */
const Stream *best_pick(const Stream *const *list, int n, double durMin, const TvCaps *c, double mbps, BestRate *out);
/* the running time used for bitrates: the title's own, else 45 min an episode, 110 a film */
int  best_dur(const cJSON *meta, const char *type);
/* the text a stream is read from (name or addon, title, file name), as the player reads it */
void best_stream_info(const Stream *s, char *out, size_t cap);
/* the tags read from that text, as the player's info chips read them ("4K", "DV · HDR10", "EAC3 Atmos 5.1") */
const char *best_res_of(const char *label);
void best_hdr_of(const char *label, char *out, size_t cap);
void best_audio_of(const char *label, char *out, size_t cap);

/* what a list shows of a stream: facts ("4K  ·  DV HDR10  ·  DTS-HD MA 7.1  ·  EN RU"), meta ("38.2 GB  ·  Direct",
   "12.1 GB  ·  484 seeds"), the release's name (the file's, else the title's line most like one; may be empty), and
   the one thing that matters most on this TV (warn, may be empty; out: it won't play here at all). c NULL = the kept
   caps; mbps < 0 = the measured speed; durMin <= 0 = a film's */
typedef enum { STREAM_UNRATED, STREAM_GOOD, STREAM_MAY_STUTTER, STREAM_STUTTER, STREAM_UNKNOWN, STREAM_UNSUPPORTED } StreamRating;
typedef struct { char facts[128], meta[96], rel[256], warn[160]; int out; StreamRating rating; } BestFacts;
void best_facts(const Stream *s, const TvCaps *c, double mbps, double durMin, BestFacts *f);

/* ---- choosing for Play ---- */
/* Fetches the streams of type/vid and picks one: at once when every addon answered, else after up to 12 s
   (30 s while nothing usable came). status(text) gets the quiet line for the player ("Choosing the best stream
   · 12 found · waiting for 2 addons") and, at the end, the pick's summary. done(s, r) gets the pick, or s NULL
   when nothing suits this TV ("No stream suits this TV. Pick one from the list"); s and r live only during
   the call. Returns a token for best_choose_cancel. */
typedef void (*BestStatusCb)(const char *text, void *ud);
typedef void (*BestDoneCb)(const Stream *s, const BestRate *r, void *ud);
void best_set_langs(const char *audio, const char *subs); /* the user's languages: streams in them first, ones naming only others last */
unsigned best_choose(const char *type, const char *vid, int durMin, BestStatusCb status, BestDoneCb done, void *ud);
void best_choose_cancel(unsigned tok);
void best_skip(const char *url);       /* a stream that failed to play: left out of the next choices (until the app restarts) */
void best_reset_skips(void); /* failed links belong to a single playback session */

void best_tick(void);                  /* once a frame: hands back worker results, runs the waits */
#endif
