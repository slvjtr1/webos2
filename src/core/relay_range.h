/* Keep the original response boundary through a mid-stream reconnect.
   All offsets refer to the producer, including bytes queued but not sent. */
#ifndef SB_RELAY_RANGE_H
#define SB_RELAY_RANGE_H
#include <stdio.h>
#include <string.h>
#include <strings.h>
typedef struct {
  long long first, end, total, length; /* end is exclusive */
  char tag[160];
  char lastMod[80];
  int status, valid;
} RelayRange;
static inline void relay_header(RelayRange *r, const char *line) {
  int code;
  if (sscanf(line, "HTTP/%*s %d", &code) == 1) {
    memset(r, 0, sizeof *r); r->status = code;
  } else if (!strncasecmp(line, "etag:", 5)) {
    const char *p = line + 5; p += strspn(p, " \t");
    size_t n = strcspn(p, "\r\n");
    if (n >= 2 && n < sizeof r->tag && *p == '"' && p[n-1] == '"') {
      memcpy(r->tag, p, n); r->tag[n] = 0;
    }
  } else if (!strncasecmp(line, "last-modified:", 14)) {
    const char *p = line + 14; p += strspn(p, " \t");
    size_t n = strcspn(p, "\r\n");
    if (n > 0 && n < sizeof r->lastMod) {
      memcpy(r->lastMod, p, n); r->lastMod[n] = 0;
    }
  } else if (!strncasecmp(line, "content-range:", 14)) {
    long long a, b, total;
    if (sscanf(line + 14, " bytes %lld-%lld/%lld", &a, &b, &total) == 3 &&
        a >= 0 && a <= b && b < total) {
      r->first = a; r->end = b+1; r->total = total;
    }
  } else if (!strncasecmp(line, "content-length:", 15)) {
    sscanf(line + 15, "%lld", &r->length);
  } else if (*line == '\r' || *line == '\n') {
    if (r->status == 200) { r->first = 0; r->total = r->end = r->length; }
    r->valid = (r->status == 200 || r->status == 206) && r->end > r->first &&
               (!r->length || r->length == r->end - r->first);
  }
}
static inline int relay_continue(const RelayRange *file, long long next, const RelayRange *part) {
  if (!file->valid || (!file->tag[0] && !file->lastMod[0])) return 0;
  if (next <= file->first || next >= file->end) return 0;
  if (!part->valid || part->status != 206 || next != part->first) return 0;
  if (file->total != part->total || file->end != part->end) return 0;
  if (file->tag[0]) return strcmp(file->tag, part->tag) == 0;
  return strcmp(file->lastMod, part->lastMod) == 0;
}
#endif
