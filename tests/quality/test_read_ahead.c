#include "core/read_ahead.h"
#include <assert.h>
#include <stdio.h>

typedef struct { size_t pos, stop; } Sink;
static int accept_bytes(void *ctx, const unsigned char *p, size_t n) {
  Sink *s = ctx;
  if (s->pos >= s->stop) return 0;
  for (size_t i = 0; i < n; i++) assert(p[i] == (unsigned char)((s->pos + i) * 17));
  s->pos += n;
  return 1;
}
static int check_block(void *ctx, const unsigned char *p, size_t n) {
  unsigned long long *pos = ctx;
  for (size_t i = 0; i < n; i += 4096) assert(p[i] == (unsigned char)((*pos+i) >> 20));
  *pos += n;
  return 1;
}
int main(int argc, char **argv) {
  assert(ahead_plan(600, 0, 1, 50, 0) == 64);
  assert(ahead_plan(600, 60, 1, 50, 0) == 4);
  assert(ahead_plan(600, 64, 1, 50, 0) == 0);
  assert(ahead_plan(200, 0, 1, 30, 0) == 12);
  assert(ahead_plan(600, 0, 1, 5, 0) == 8);
  assert(ahead_plan(600, 0, 1, 50, 10000) == 0);
  if (argc > 1 && !strcmp(argv[1], "--large")) {
    ReadAhead buf;
    unsigned long long bytes = 0;
    static unsigned char chunk[1 << 20];
    assert(ahead_open(&buf, 4 << 20, check_block, &bytes));
    for (unsigned i = 0; i < 24 * 1024; i++) {
      memset(chunk, (unsigned char)i, sizeof chunk);
      assert(ahead_push(&buf, chunk, sizeof chunk));
    }
    assert(ahead_finish(&buf) && bytes == (24ull << 30));
    printf("PASS %llu bytes, 4 MiB rolling buffer\n", bytes);
  }
  assert(!ahead_budget(-1) && !ahead_budget(72));
  assert(ahead_budget(85) == 4 && ahead_budget(130) == 12);
  assert(ahead_budget(250) == 24 && ahead_budget(600) == 48);
  ReadAhead q;
  unsigned char data[65537];
  Sink s = {0, 1u << 29};
  assert(!ahead_open(&q, 0, accept_bytes, &s));
  assert(ahead_open(&q, 130049, accept_bytes, &s));
  size_t pos = 0;
  for (size_t i = 1; i < 1200; i++) {
    size_t n = i * 13579 % sizeof data;
    for (size_t k = 0; k < n; k++) data[k] = (unsigned char)((pos + k) * 17);
    assert(ahead_push(&q, data, n)); pos += n;
  }
  assert(ahead_finish(&q) && pos == s.pos);
  for (int i = 0; i < 50; i++) {
    s.pos = s.stop = 0;
    assert(ahead_open(&q, 127, accept_bytes, &s));
    assert(!ahead_push(&q, data, sizeof data));
    assert(!ahead_finish(&q));
  }
  assert(ahead_open(&q, 32, accept_bytes, &s));
  assert(ahead_finish(&q));
  printf("PASS %zu bytes, wraparound, interrupted seeks, empty response, memory limits\n", pos);
}
