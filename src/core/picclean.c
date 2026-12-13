/* Recovery only. Playback no longer changes TV picture settings. */
#include "core/picclean.h"
#include "core/store.h"
#include "platform/plat.h"
#include "cJSON.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define SAVED_KEY "picCleanSaved"
static int started, restored;
static void *restore(void *payload) {
  char *reply = plat_luna_call("luna://com.webos.settingsservice/setSystemSettings", payload, 3000);
  free(payload);
  cJSON *result = reply ? cJSON_Parse(reply) : NULL;
  if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(result, "returnValue")))
    __atomic_store_n(&restored, 1, __ATOMIC_RELEASE);
  cJSON_Delete(result);
  free(reply);
  return NULL;
}
void picclean_quit(void) {
  if (__atomic_exchange_n(&restored, 0, __ATOMIC_ACQUIRE)) {
    store_remove(SAVED_KEY);
    store_flush();
  }
}
void picclean_tick(void) {
  picclean_quit();
  if (started) return;
  started = 1;
  const cJSON *saved = store_node(SAVED_KEY);
  if (!cJSON_IsObject(saved) || !cJSON_GetArraySize(saved)) return;
  static const char *keys[] = { "noiseReduction", "mpegNoiseReduction", "smoothGradation",
                                "edgeEnhancer", "superResolution", "sharpness" };
  cJSON *req = cJSON_CreateObject();
  cJSON *settings = cJSON_AddObjectToObject(req, "settings");
  if (!settings) { cJSON_Delete(req); return; }
  cJSON_AddStringToObject(req, "category", "picture");
  for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(saved, keys[i]);
    if (cJSON_IsString(v)) cJSON_AddStringToObject(settings, keys[i], v->valuestring);
  }
  char *payload = cJSON_GetArraySize(settings) ? cJSON_PrintUnformatted(req) : NULL;
  cJSON_Delete(req);
  if (!payload) return;
  pthread_t t;
  if (pthread_create(&t, NULL, restore, payload)) free(payload);
  else pthread_detach(t);
}
