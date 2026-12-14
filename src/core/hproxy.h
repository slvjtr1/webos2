/* Streams that need their own request headers (an addon's behaviorHints.proxyHeaders): the TV's media pipeline is
   given a local address instead, and a small proxy on 127.0.0.1 (this device only) fetches the real one with those
   headers on every request (ranges included), its response headers replaced where the addon says so. The subtitle
   reader, the size and hash reads go through the same address, so every request for that stream carries them. */
#ifndef SB_HPROXY_H
#define SB_HPROXY_H
#include <stddef.h>
/* the local address for url with reqHdrs / respHdrs ("Name: value" lines); 0 when the proxy cannot start (then url) */
int hproxy_url(const char *url, const char *reqHdrs, const char *respHdrs, char *out, size_t cap);
/* same as hproxy_url, with maxQual=1 to lock HLS master playlists to highest resolution & bitrate variants */
int hproxy_hls_url(const char *url, const char *reqHdrs, const char *respHdrs, int maxQual, char *out, size_t cap);

/* A file the TV plays through here so the app sees its bytes as they pass (the subtitle reader takes its subtitle
   blocks from them: no second download beside the film). A new local address each call; the tap's ud is held (ref +1)
   until the address is let go or replaced. open is called per connection with the file offset of its first byte, feed
   with the bytes in order as they go to the TV, close at its end; all on the proxy's threads */
typedef struct { void *(*open)(void *ud, long long at); void (*feed)(void *st, const unsigned char *p, long n); void (*close)(void *st); void (*ref)(void *ud, int d); } HpTapOps;
int  hproxy_tap_url(const char *url, const HpTapOps *ops, void *ud, char *out, size_t cap); /* 0: no proxy (out = url) */
void hproxy_smart_cache(int enabled, int saver, double mbps);
int  hproxy_cache_bytes(const char *localUrl);
double    hproxy_rx_bps(void);
long long hproxy_session_rx_bytes(void);
void      hproxy_prioritize_video(int busy);
int       hproxy_video_busy(void);
void      hproxy_note_seek(void);
unsigned  hproxy_seek_epoch(void);
void hproxy_tap_set(const char *localUrl, const HpTapOps *ops, void *ud); /* the tap given (or replaced) later: the address made before its ud existed */
void hproxy_tap_off(const char *localUrl);                    /* the tap let go (its ud released); the address still relays */

/* A file whose only sound the TV can't decode, or whose picture is Dolby Vision profile 7, converted on this device
   (libsbdts: video copied, a profile 7 picture as 8.1, the sound as Dolby Digital or as it is) and served as local HLS: /h/<id>/index.m3u8 and /h/<id>/<n>.ts, or, for a file without a keyframe index,
   one stream /h/<id>/all.ts?t=<seconds>. One conversion at a time; calls for the main thread (the work is on threads) */
typedef struct { int indexed, outCh, dvIn, dvOut; double dur; char vcodec[16], path[96]; } HlsConvInfo;
enum { HC_NOINDEX = 1, HC_DV81 = 2, HC_COPYAUDIO = 4 };          /* the file is known to have no Cues; profile 7 as 8.1; the audio track as it is */
int  hls_conv_available(void);                                  /* the converter library is installed */
void hls_conv_start(const char *url, int audioOrd, int flags);  /* audioOrd among the file's audio tracks (-1 the first DTS / TrueHD) */
int  hls_conv_poll(char *url, size_t cap, char *why, size_t whyCap, HlsConvInfo *info); /* 0 opening, 1 ready (url to load), -1 failed (why) */
void hls_conv_stop(void);
/* how the conversion kept pace since its start: segments made, their length, the time making them and the part of it
   spent waiting for the source's bytes (seconds) */
void hls_conv_pace(int *made, double *len, double *wall, double *reading);
#endif
