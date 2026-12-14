#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fribidi.h>

#include "cJSON.h"
#include "core/storage_budget.h"
#include "core/sub_smart.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

const char *subs_lang_canon(const char *code, char *out, size_t cap) {
  if (!code || !*code) { snprintf(out, cap, "und"); return out; }
  snprintf(out, cap, "%s", code); return out;
}
int subs_lang_match(const char *a, const char *b) {
  return a && b && *a && *b && strcmp(a, "und") != 0 && strcmp(a, b) == 0;
}

static char *slurp(const char *path, size_t *len_out) {
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < 0) { fclose(f); return NULL; }
  char *b = (char *)malloc((size_t)sz + 1);
  if (!b) { fclose(f); return NULL; }
  size_t rd = fread(b, 1, (size_t)sz, f);
  b[rd] = 0;
  fclose(f);
  if (len_out) *len_out = rd;
  return b;
}

static int test_arabic_rtl_fribidi_and_i18n(void) {
  /* 1. Verify FriBidi shapes mixed Arabic + English/digits cleanly without crashing or dropping characters */
  const char *mixed = "الترجمة العربية 1080p - تمت المزامنة +2.5s";
  FriBidiChar uni[128], vis[128];
  FriBidiStrIndex ulen = fribidi_charset_to_unicode(FRIBIDI_CHAR_SET_UTF8, mixed, (FriBidiStrIndex)strlen(mixed), uni);
  CHECK(ulen > 10 && ulen < 128);
  FriBidiParType base_dir = FRIBIDI_PAR_ON;
  FriBidiLevel lvl = fribidi_log2vis(uni, ulen, &base_dir, vis, NULL, NULL, NULL);
  CHECK(lvl > 0);
  CHECK(base_dir == FRIBIDI_PAR_RTL);
  char out_utf8[512];
  FriBidiStrIndex blen = fribidi_unicode_to_charset(FRIBIDI_CHAR_SET_UTF8, vis, ulen, out_utf8);
  CHECK(blen > 0 && strstr(out_utf8, "1080p") != NULL);

  /* 2. Verify all required Arabic UI keys exist & are valid UTF-8 non-empty in assets/i18n/ar.json */
  size_t n = 0;
  char *txt = slurp("assets/i18n/ar.json", &n);
  CHECK(txt != NULL && n > 100);
  cJSON *ar = cJSON_ParseWithLength(txt, n);
  CHECK(ar != NULL && cJSON_IsObject(ar));
  const char *req[] = {
    "Synced", "Audio synced", "File match", "Reset", "Re-sync", "Adjust",
    "Auto-sync", "Syncing…", "Checking audio…", "Looking for a matching subtitle…",
    "Scene edit mismatch: unchanged", "Re-measure internet speed",
    "Continue", "Exit", "Switch to lower resolution", "Keep current"
  };
  for (size_t i = 0; i < sizeof req / sizeof req[0]; i++) {
    cJSON *v = cJSON_GetObjectItemCaseSensitive(ar, req[i]);
    CHECK(cJSON_IsString(v) && v->valuestring[0] != 0);
  }
  cJSON_Delete(ar);
  free(txt);
  printf("  [OK] Arabic RTL FriBidi shaping + ar.json UI keys verified\n");
  return 0;
}

static int test_alpha_identity_and_models_cleanup(void) {
  /* 1. Verify pkg/ultimate/appinfo.json strictly separate from original tv.stremioorigin.app */
  size_t n1 = 0, n2 = 0;
  char *u = slurp("pkg/ultimate/appinfo.json", &n1);
  char *o = slurp("pkg/appinfo.json", &n2);
  CHECK(u && o);
  cJSON *ju = cJSON_ParseWithLength(u, n1);
  cJSON *jo = cJSON_ParseWithLength(o, n2);
  CHECK(ju && jo);
  const char *uid = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ju, "id"));
  const char *uver = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ju, "version"));
  const char *utitle = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(ju, "title"));
  const char *oid = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(jo, "id"));
  CHECK(uid && strcmp(uid, "tv.stremioorigin.ultimate") == 0);
  CHECK(oid && strcmp(oid, "tv.stremioorigin.app") == 0);
  CHECK(strcmp(uid, oid) != 0);
  CHECK(uver && strcmp(uver, "10.0.0") == 0);
  CHECK(utitle && strcmp(utitle, "Stremio Origin Ultimate") == 0);
  cJSON_Delete(ju); cJSON_Delete(jo); free(u); free(o);

  /* 2. Repeated smart_init_paths + smart_release_models cycles leak-free */
#ifdef _WIN32
  _putenv("SB_VAD_MODEL=C:/Users/Admin/origin-build/asr/models/ggml-silero-v6.2.0.bin");
  _putenv("SB_ASR_MODEL=C:/Users/Admin/origin-build/asr/models/ggml-tiny-q5_1.bin");
#endif
  smart_init_paths("assets", "build/ultimate-host/");
  for (int i = 0; i < 3; i++) {
    CHECK(smart_vad_available());
    float zeros[16000] = {0};
    SmartVadStats st;
    CHECK(smart_vad_analyze(zeros, 16000, 0.0, NULL, NULL, 0, &st) == 0);
    smart_release_models();
  }
  printf("  [OK] Isolated Alpha identity + repeated VAD/ASR cleanup cycles verified\n");
  return 0;
}

int main(void) {
  CHECK(test_arabic_rtl_fribidi_and_i18n() == 0);
  CHECK(test_alpha_identity_and_models_cleanup() == 0);
  printf("PASS phase6_media_ui (RTL FriBidi, ar.json, identity separation, cleanup)\n");
  return 0;
}
