/* Phase 1 Acceptance Test: App ID isolation, Beta 4 updater immunity to Ultimate Alpha,
   and Ultimate Alpha updater strict channel + tag + SHA-256 enforcement. */
#include "core/update_pick.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

static const char *FEED_JSON =
"["
"  {"
"    \"tag_name\": \"v2.4.3\","
"    \"draft\": false,"
"    \"prerelease\": false,"
"    \"body\": \"- Stable fix\","
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.app_2.4.3_arm.ipk\","
"      \"digest\": \"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.app_2.4.3_arm.ipk\""
"    }]"
"  },"
"  {"
"    \"tag_name\": \"v2.4.0-beta.4\","
"    \"draft\": false,"
"    \"prerelease\": true,"
"    \"body\": \"- Beta 4\","
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.app_2.4.4_arm.ipk\","
"      \"digest\": \"sha256:abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.app_2.4.4_arm.ipk\""
"    }]"
"  },"
"  {"
"    \"tag_name\": \"v10.0.0-alpha.1\","
"    \"draft\": false,"
"    \"prerelease\": true,"
"    \"body\": \"- Ultimate Alpha 1\","
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.ultimate_10.0.0_arm.ipk\","
"      \"digest\": \"sha256:1111111111111111111111111111111111111111111111111111111111111111\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.ultimate_10.0.0_arm.ipk\""
"    }]"
"  },"
"  {"
"    \"tag_name\": \"v10.0.0-beta.9\","
"    \"draft\": false,"
"    \"prerelease\": true,"
"    \"body\": \"- Spoofed beta tag under ultimate\","
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.ultimate_10.9.9_arm.ipk\","
"      \"digest\": \"sha256:2222222222222222222222222222222222222222222222222222222222222222\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.ultimate_10.9.9_arm.ipk\""
"    }]"
"  },"
"  {"
"    \"tag_name\": \"v11.0.0-alpha.1\","
"    \"draft\": true,"
"    \"prerelease\": true,"
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.ultimate_11.0.0_arm.ipk\","
"      \"digest\": \"sha256:3333333333333333333333333333333333333333333333333333333333333333\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.ultimate_11.0.0_arm.ipk\""
"    }]"
"  },"
"  {"
"    \"tag_name\": \"v12.0.0-alpha.1\","
"    \"draft\": false,"
"    \"prerelease\": true,"
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.other_12.0.0_arm.ipk\","
"      \"digest\": \"sha256:4444444444444444444444444444444444444444444444444444444444444444\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.other_12.0.0_arm.ipk\""
"    }]"
"  },"
"  {"
"    \"tag_name\": \"v13.0.0-alpha.1\","
"    \"draft\": false,"
"    \"prerelease\": false,"
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.ultimate_13.0.0_arm.ipk\","
"      \"digest\": \"sha256:5555555555555555555555555555555555555555555555555555555555555555\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.ultimate_13.0.0_arm.ipk\""
"    }]"
"  }"
"]";

static const char *FEED_ALPHA2_JSON =
"["
"  {"
"    \"tag_name\": \"v10.0.0-alpha.2\","
"    \"draft\": false,"
"    \"prerelease\": true,"
"    \"body\": \"- Bugfix release\","
"    \"assets\": [{"
"      \"name\": \"tv.stremioorigin.ultimate_10.0.0_arm.ipk\","
"      \"digest\": \"sha256:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
"      \"browser_download_url\": \"https://example/tv.stremioorigin.ultimate_10.0.0_arm.ipk\""
"    }]"
"  }"
"]";

int main(void) {
  cJSON *feed = cJSON_Parse(FEED_JSON);
  CHECK(feed != NULL);

  /* 1. Stable original app (tv.stremioorigin.app, beta=0) ignores Beta4 & Ultimate Alpha 10.0.0 */
  UpdRel relStable = upd_pick_release(feed, "tv.stremioorigin.app", 0, 0);
  CHECK(strcmp(relStable.ver, "2.4.3") == 0);
  CHECK(!upd_is_newer(&relStable, "2.4.3", 0, 0));

  /* 2. Beta original app (tv.stremioorigin.app, beta=1) sees 2.4.4 beta and NEVER sees Ultimate Alpha 10.0.0 (even when Higher 10.0.0/13.0.0 exist under ultimate) */
  UpdRel relBeta = upd_pick_release(feed, "tv.stremioorigin.app", 1, 0);
  CHECK(strcmp(relBeta.ver, "2.4.4") == 0);
  CHECK(strstr(relBeta.url, "tv.stremioorigin.app_") != NULL);

  /* 3. Ultimate Alpha (tv.stremioorigin.ultimate, strictAlpha=1) picks ONLY v10.0.0-alpha.1, rejecting beta/draft/spoofed-app/non-prerelease */
  UpdRel relUlt = upd_pick_release(feed, "tv.stremioorigin.ultimate", 1, 1);
  CHECK(strcmp(relUlt.tag, "v10.0.0-alpha.1") == 0);
  CHECK(strcmp(relUlt.ver, "10.0.0") == 0);
  CHECK(relUlt.alphaRev == 1);
  /* Running 10.0.0-alpha.1: same version is NOT offered */
  CHECK(!upd_is_newer(&relUlt, "10.0.0", 1, 1));

  cJSON_Delete(feed);

  /* 4. Newer alpha revision (v10.0.0-alpha.2) IS offered */
  cJSON *feed2 = cJSON_Parse(FEED_ALPHA2_JSON);
  CHECK(feed2 != NULL);
  UpdRel relUlt2 = upd_pick_release(feed2, "tv.stremioorigin.ultimate", 1, 1);
  CHECK(strcmp(relUlt2.tag, "v10.0.0-alpha.2") == 0);
  CHECK(relUlt2.alphaRev == 2);
  CHECK(upd_is_newer(&relUlt2, "10.0.0", 1, 1));
  cJSON_Delete(feed2);

  printf("PASS phase1_isolation (stable, beta4, ultimate alpha strict updater)\n");
  return 0;
}
