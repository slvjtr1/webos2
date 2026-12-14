#include "core/link_probe.h"
#include "core/relay_range.h"
#include "core/sub_rank.h"
#include <assert.h>

static RelayRange reply(const char *range, const char *tag) {
  RelayRange r = {0};
  relay_header(&r, "HTTP/1.1 302 Found");
  relay_header(&r, "ETag: \"old\"");
  relay_header(&r, range ? "HTTP/2 206" : "HTTP/2 200");
  relay_header(&r, range ? range : "Content-Length: 24000000000");
  if (tag) relay_header(&r, tag);
  relay_header(&r, "\r\n");
  return r;
}
int main(void) {
  LinkProbe p = {0};
  probe_chunk(&p, 262144, 100);
  probe_chunk(&p, 10000, 200);
  assert(!probe_result(&p, 200));
  probe_chunk(&p, PROBE_SIZE-p.bytes, 1100);
  assert(probe_result(&p, 200) == 65 && !probe_result(&p, 429));
  assert(probe_fresh(20, 1000, 2000));
  assert(!probe_fresh(20, 1000, 1000+7.*86400000));
  assert(!probe_fresh(20, 2000, 1000) && !probe_fresh(0, 1000, 2000));
  const char *tag = "ETag: \"file1\"\r\n";
  RelayRange file = reply(NULL, tag);
  const char *rg = "Content-Range: bytes 20000000000-23999999999/24000000000";
  RelayRange part = reply(rg, tag);
  assert(relay_continue(&file, 20000000000LL, &part));
  assert(!relay_continue(&file, 20000000001LL, &part));
  assert(!relay_continue(&file, 20000000000LL, &file));
  part = reply(rg, "ETag: \"file2\"");
  assert(!relay_continue(&file, 20000000000LL, &part));
  part = reply(rg, "ETag: W/\"file1\"");
  assert(!relay_continue(&file, 20000000000LL, &part));
  part = reply("Content-Range: bytes 20000000000-23999999999/25000000000", tag);
  assert(!relay_continue(&file, 20000000000LL, &part));
  const char *movie = "Example.S01E05.WEB-DL.H265-GRP.mkv";
  SubEntry e = {.from = SUB_ADDON, .url = "a", .rel = "Example.S01E05.BluRay", .fps = 25};
  int bad = sub_rank(&e, movie, 24, 0, 1, 0);
  e.fps = 24;
  strcpy(e.rel, "Example.S01E05.WEB-DL.H265-GRP.srt");
  int good = sub_rank(&e, movie, 24, 0, 1, 0);
  assert(good > bad && sub_rank(&e, movie, 24, 0, 1, 1) < 0);
  e.hm = 1; assert(sub_rank(&e, movie, 24, 0, 1, 0) > good);
  e.forced = 1; assert(sub_rank(&e, movie, 24, 0, 1, 0) < good);
  strcpy(e.rel, "Example.S01.E06.WEB-DL");
  assert(sub_rank(&e, movie, 24, 1, 1, 0) < 0);
  puts("PASS link sample, expiry, 64-bit ranges, changed files, subtitle selection");
}
