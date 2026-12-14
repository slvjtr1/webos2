/* A single HTTP response owns its queue. Producer and consumer never reuse a
   byte until the socket has accepted it. No file offsets survive a seek. */
#ifndef SB_READ_AHEAD_H
#define SB_READ_AHEAD_H
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef int (*AheadWrite)(void *, const unsigned char *, size_t);
typedef struct {
  pthread_t thread;
  pthread_mutex_t lock;
  pthread_cond_t changed;
  unsigned char *bytes;
  size_t cap, head, used;
  int eof, failed;
  AheadWrite write;
  void *ctx;
} ReadAhead;

static int ahead_budget(int freeMB) {
  return freeMB >= 400 ? 48 : freeMB >= 240 ? 24 : freeMB >= 128 ? 12 : freeMB >= 80 ? 4 : 0;
}

/* Aim for 12 seconds in Data saver. Cap the aggregate even during a
   seek. Small videos and short range requests use smaller allocations. */
static int ahead_plan(int freeMB, int inUse, int saver, double mbps, long long remaining) {
  int mb = ahead_budget(freeMB);
  if (saver) {
    if (freeMB >= 560) mb = 64;
    int target = mbps > 0 && mbps < 44 ? (int)(mbps * 1.5) + 1 : 64;
    if (target < 8) target = 8;
    if (mb > target) mb = target;
  }
  int available = (saver ? 64 : 48) - inUse;
  if (mb > available) mb = available;
  if (remaining > 0 && remaining < ((long long)64 << 20)) {
    int left = (int)((remaining + 1048575) >> 20);
    if (mb > left) mb = left;
  }
  return mb >= 4 ? mb : 0;
}

static void *ahead_drain(void *arg) {
  ReadAhead *q = arg;
  pthread_mutex_lock(&q->lock);
  for (;;) {
    while (!q->used && !q->eof) pthread_cond_wait(&q->changed, &q->lock);
    if (!q->used) break;
    size_t n = q->cap - q->head;
    if (n > q->used) n = q->used;
    if (n > 128 * 1024) n = 128 * 1024;
    const unsigned char *p = q->bytes + q->head;
    pthread_mutex_unlock(&q->lock);
    int ok = q->write(q->ctx, p, n);
    pthread_mutex_lock(&q->lock);
    if (!ok) { q->failed = 1; pthread_cond_signal(&q->changed); break; }
    q->head = (q->head + n) % q->cap;
    q->used -= n;
    pthread_cond_signal(&q->changed);
  }
  pthread_mutex_unlock(&q->lock);
  return NULL;
}

static int ahead_open(ReadAhead *q, size_t cap, AheadWrite write, void *ctx) {
  memset(q, 0, sizeof *q);
  if (!cap || !(q->bytes = malloc(cap))) return 0;
  q->cap = cap; q->write = write; q->ctx = ctx;
  if (!pthread_mutex_init(&q->lock, NULL)) {
    if (!pthread_cond_init(&q->changed, NULL)) {
      if (!pthread_create(&q->thread, NULL, ahead_drain, q)) return 1;
      pthread_cond_destroy(&q->changed);
    }
    pthread_mutex_destroy(&q->lock);
  }
  free(q->bytes); q->bytes = NULL;
  return 0;
}

static int ahead_push(ReadAhead *q, const unsigned char *p, size_t n) {
  pthread_mutex_lock(&q->lock);
  while (n) {
    while (q->used == q->cap && !q->failed) pthread_cond_wait(&q->changed, &q->lock);
    if (q->failed) break;
    size_t tail = (q->head + q->used) % q->cap, k = q->cap - tail;
    if (k > q->cap - q->used) k = q->cap - q->used;
    if (k > n) k = n;
    memcpy(q->bytes + tail, p, k);
    q->used += k; p += k; n -= k;
    pthread_cond_signal(&q->changed);
  }
  pthread_mutex_unlock(&q->lock);
  return n == 0;
}

static inline void ahead_cancel(ReadAhead *q) {
  if (!q || !q->bytes) return;
  pthread_mutex_lock(&q->lock);
  q->failed = 1; q->eof = 1;
  pthread_cond_broadcast(&q->changed);
  pthread_mutex_unlock(&q->lock);
}

static int ahead_finish(ReadAhead *q) {
  pthread_mutex_lock(&q->lock);
  q->eof = 1;
  pthread_cond_broadcast(&q->changed);
  pthread_mutex_unlock(&q->lock);
  pthread_join(q->thread, NULL);
  pthread_cond_destroy(&q->changed);
  pthread_mutex_destroy(&q->lock);
  free(q->bytes); q->bytes = NULL;
  return !q->failed;
}
#endif
