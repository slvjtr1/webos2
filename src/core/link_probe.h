/* One bounded cold-start measurement. Skip connection setup and the
   initial burst. A failed/short transfer is not evidence of a slow line. */
#ifndef SB_LINK_PROBE_H
#define SB_LINK_PROBE_H
#include <stdint.h>
#include <math.h>
#define PROBE_SIZE (8u << 20)
typedef struct { unsigned bytes, warm; uint32_t start, end; } LinkProbe;
static inline void probe_chunk(LinkProbe *p, unsigned n, uint32_t now) {
  p->bytes += n;
  if (!p->warm && p->bytes >= (256u << 10)) { p->warm = p->bytes; p->start = now; }
  p->end = now;
}
static inline double probe_result(const LinkProbe *p, int status) {
  uint32_t ms = p->end - p->start;
  if (status != 200 || p->bytes != PROBE_SIZE || !p->warm || ms < 25) return 0;
  return floor((p->bytes - p->warm) * .08 / ms) / 10;
}
static inline int probe_fresh(double rate, double stamp, double now) {
  return isfinite(rate) && rate > 0 && stamp > 0 && stamp <= now && now - stamp < 7 * 86400000.;
}
#endif
