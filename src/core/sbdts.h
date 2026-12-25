/* The sound converter library's interface (libsbdts, loaded on demand by hproxy.c the first time a file's only sound
   is one the TV can't decode, or its picture is Dolby Vision profile 7). A source is a Matroska or MP4 file read
   through the app's own range reader; out come MPEG-TS segments (or one continuous stream) with the video copied (a
   profile 7 picture as single-layer profile 8.1) and the chosen audio track as Dolby Digital, or as it is.
   Calls block: they run on the proxy's threads, one run at a time per source. */
#ifndef SB_DTS_H
#define SB_DTS_H
#include <stddef.h>
#define SBD_API_VERSION 2
#define SBD_NOINDEX 1
#define SBD_DV81 2       /* a Dolby Vision profile 7 picture goes out as profile 8.1: its enhancement layer dropped, each RPU rewritten */
#define SBD_COPYAUDIO 4  /* the chosen audio track goes out as it is (not decoded) */
typedef struct SbdSrc SbdSrc;
typedef int (*sbd_read)(void *ud, long long pos, unsigned char *buf, int len);   /* bytes read, 0 at the end, < 0 failed */
typedef int (*sbd_write)(void *ud, const unsigned char *p, int n);                /* n, or < 0 to stop the run */
typedef struct {
  double dur;                    /* seconds */
  int nseg, indexed;             /* indexed 0: no keyframe index (Matroska without Cues): one continuous stream only */
  int width, height, inCh, outCh, outKbps;
  int dvIn, dvOut;               /* the picture's Dolby Vision profile in the file and as it goes out (0 none) */
  char vcodec[16], acodec[16], path[96];   /* "hevc", "dts", "DTS core decoded, AC3 5.1 640 kb/s" */
} sbd_info;
typedef struct { long long bytes; long vpkts, apkts; double first, last, cpu, wall, readWait; int fresh; size_t peakQueue; long rpuOk, rpuBad, elDropped; } sbd_stats;
typedef struct {
  int         (*api)(void);
  const char *(*version)(void);
  /* opens the file and reads its keyframe index (Matroska: the Cues). audioOrd: which audio track, counted among the
     file's audio tracks from 0, -1 = the first DTS / TrueHD one (with SBD_COPYAUDIO: the first one). flags: SBD_NOINDEX, the file is known to have no Cues; SBD_DV81, SBD_COPYAUDIO. Segments group keyframes to at least segTarget s.
     *stop (may be NULL) breaks the reads off. NULL with the reason in err */
  SbdSrc     *(*open)(sbd_read rd, void *ud, long long size, int audioOrd, int flags, double segTarget, volatile int *stop, char *err, int errn);
  const sbd_info *(*info)(SbdSrc *s);
  double      (*seg_start)(SbdSrc *s, int seg);
  double      (*seg_dur)(SbdSrc *s, int seg);
  /* seg >= 0: segment seg (continued without a seek when it follows the last one run); seg < 0: one stream from the
     keyframe at or before `from` to the end. Written through w as it is made. 0 done, -1 failed (err), -2 stopped */
  int         (*run)(SbdSrc *s, int seg, double from, sbd_write w, void *ud, volatile int *stop, sbd_stats *st, char *err, int errn);
  void        (*close)(SbdSrc *s);
} sbd_api;

/* Seek previews, optional: only a library built with its video decoders has it (looked up as "sbd_prev_get" after
   loading; absent: no previews, the sound conversion above unchanged either way). One keyframe in, one small picture
   out: no demuxer, the frame's bytes as the file holds them (Matroska: length-prefixed NAL units, the track's
   CodecPrivate as extradata). Not thread-safe per decoder: one caller per handle. */
#define SBD_PREV_VERSION 1
typedef struct {
  int   (*api)(void);
  /* codecId as Matroska names it ("V_MPEG4/ISO/AVC", "V_MPEGH/ISO/HEVC") or plain ("h264", "hevc"). extra: avcC / hvcC
     (frames length-prefixed, as MKV and MP4 hold them) or start-code parameter sets (frames with start codes), or none
     (the parameter sets inside each frame). NULL: not one it decodes, or no memory */
  void *(*open)(const char *codecId, const unsigned char *extra, int extraLen);
  /* the keyframe decoded (loop filter off, one thread) and box-averaged to w x h RGB (w*h*3 bytes at rgb); srcW/srcH
     its coded size, dar its display aspect (0 unknown), dark 1 when nearly black. 0 a picture, < 0 none (the
     decoder is flushed either way: the next frame can follow) */
  int   (*frame)(void *dec, const unsigned char *data, int len, int w, int h, unsigned char *rgb, int *srcW, int *srcH, float *dar, int *dark);
  void  (*close)(void *dec);
} sbd_prev_api;

/* Picture subtitles, optional: only a library built with its subtitle decoders has it (looked up as "sbd_sub_get";
   absent: the app draws no picture subtitles of its own). One packet in (a Matroska block, decompressed), the picture
   it leaves on screen out, as RGBA rectangles on the track's own canvas. Not thread-safe per decoder: one caller per
   handle (the app's subtitle thread, never the drawing one). */
#define SBD_SUB_VERSION 1
#define SBD_SUB_MAXR 16                 /* rectangles kept per picture (more: the rest dropped, said in the result) */
#define SBD_SUB_MAXBYTES (8 << 20)      /* the RGBA of one picture at most (more: none, the packet counts as bad) */
typedef struct { int x, y, w, h; unsigned char *rgba; } sbd_sub_rect;  /* w*h*4 bytes, straight alpha, on the canvas */
typedef struct {
  int n, dropped;                  /* rectangles (0: the screen cleared), and those over SBD_SUB_MAXR left out */
  int cw, ch;                      /* the canvas the rectangles sit on (the video frame the subtitles were made for) */
  double start, end;               /* seconds after the packet's own time; end < 0: until the next picture */
  sbd_sub_rect r[SBD_SUB_MAXR];
} sbd_sub_frame;
typedef struct {
  int   (*api)(void);
  /* codecId as Matroska names it: "S_HDMV/PGS", "S_VOBSUB", "S_DVBSUB"; extra: the track's CodecPrivate (VobSub: its
     .idx text with the palette and size; DVB: its page ids). NULL: not one it decodes, or no memory */
  void *(*open)(const char *codecId, const unsigned char *extra, int extraLen);
  /* one packet: 1 a picture (out filled, sbd_sub_free_frame after), 0 none from this packet (a part of a set), < 0 a
     bad packet (skipped: the decoder can take the next one) */
  int   (*decode)(void *dec, const unsigned char *data, int len, sbd_sub_frame *out);
  void  (*free_frame)(sbd_sub_frame *f);
  void  (*flush)(void *dec);       /* forget every earlier packet (a seek, or a chain decoded again from its start) */
  void  (*close)(void *dec);
} sbd_sub_api;

/* Cross-source external audio, optional: only a library built with its audio decoders has it (looked up as
   "sbd_extaud_get" after loading). Opens a Matroska, MP4, or audio-only file through the app's range reader with
   AVDISCARD_ALL on video/subtitle streams (no video decoding, chunk-level video skipping for MP4/MOV and SimpleBlock
   skipping for Matroska), decodes and resamples one selected audio track to 48 kHz stereo signed 16-bit PCM. */
#define SBD_EXTAUD_VERSION 1
#define SBD_EXTAUD_MAX_TRACKS 16
#define SBD_EXTAUD_MAX_CHAPS  64
typedef struct SbdExtAud SbdExtAud;
typedef struct {
  int ord;                         /* 0-based index among audio tracks */
  int channels, sampleRate, def;
  char lang[16], codec[16], title[64];
} sbd_extaud_track;
typedef struct {
  double start;
  char name[64];
} sbd_extaud_chap;
typedef struct {
  double dur, startTime, videoFps;
  int ntracks, selOrd, nchaps;
  int isMkv, isAudioOnly, videoSkipOn; /* videoSkipOn: 1 when container allows skipping video bytes over HTTP */
  sbd_extaud_track tracks[SBD_EXTAUD_MAX_TRACKS];
  sbd_extaud_chap chaps[SBD_EXTAUD_MAX_CHAPS];
} sbd_extaud_info;
typedef struct {
  int         (*api)(void);
  /* audioOrd: 0-based index among audio tracks (-1 = default / first playable).
     stop (may be NULL) interrupts opening immediately. Returns NULL with reason in err. */
  SbdExtAud  *(*open)(sbd_read rd, void *ud, long long size, int audioOrd, volatile int *stop, char *err, int errn);
  const sbd_extaud_info *(*info)(SbdExtAud *a);
  int         (*select_track)(SbdExtAud *a, int audioOrd, char *err, int errn);
  int         (*seek)(SbdExtAud *a, double sec);
  /* Decodes up to maxFrames stereo s16 frames (48 kHz) into dst. Writes PTS (s) of first frame to *outPts.
     Returns frames > 0, 0 on EOF, -1 on error, -2 if *stop became non-zero. */
  int         (*read_pcm)(SbdExtAud *a, short *dst, int maxFrames, double *outPts, volatile int *stop);
  void        (*close)(SbdExtAud *a);
} sbd_extaud_api;
#endif
