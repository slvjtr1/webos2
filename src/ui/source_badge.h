#ifndef SB_SOURCE_BADGE_H
#define SB_SOURCE_BADGE_H
#include "core/best.h"
#include "core/i18n.h"
#include "ui/gfx.h"
#include "ui/text.h"

static inline const char *source_badge_label(StreamRating rating) {
  return rating == STREAM_UNKNOWN ? T("Unknown") :
         rating == STREAM_UNSUPPORTED ? T("Unsupported") :
         rating == STREAM_GOOD ? T("Likely smooth") :
         rating == STREAM_STUTTER ? T("High risk") : T("May stutter");
}
static inline float source_badge_reserve(void) {
  float maxWidth = 0;
  for (int i = STREAM_GOOD; i <= STREAM_UNSUPPORTED; ++i) {
    float width = text_width(source_badge_label((StreamRating)i), 22, 700, 0);
    if (width > maxWidth) maxWidth = width;
  }
  return maxWidth + 28 + 14;
}
/* A solid background keeps the label legible on both focus and video. */
static inline float source_badge(StreamRating rating, float edge, float cy, int rtl) {
  if (rating == STREAM_UNRATED) return 0;
  const char *label = source_badge_label(rating);
  uint32_t color = rating == STREAM_UNKNOWN ? RGB(184, 195, 212) : rating == STREAM_GOOD ? RGB(73, 226, 140) :
                   (rating == STREAM_STUTTER || rating == STREAM_UNSUPPORTED) ? RGB(255, 100, 108) : RGB(255, 215, 65);
  float width = text_width(label, 22, 700, 0) + 28;
  float left = rtl ? edge : edge - width;
  gfx_rrect(left, cy - 16, width, 32, 10, color);
  text_draw(label, left + 14, cy - text_line_height(22) / 2, 22, 700,
            RGB(12, 17, 22), 0, 0, ALIGN_LEFT);
  return width + 14;
}
#endif
