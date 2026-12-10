/* LG webOS: the compositor needs the app's identity in the environment before SDL starts, the
   Wayland driver, and the hint that hands the Back key to the app (otherwise the system takes
   it). Remote keys arrive as scancodes defined by the TV's SDL. */
#include "platform/plat.h"
#include "core/keys.h"
#include "core/applog.h"
#include "cJSON.h"
#include <SDL2/SDL_webOS.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dlfcn.h>

static char assetDir[1024], dataDir[1024], devName[160];
/* the folder takes a new file (a mount can be read-only, a folder another user's) */
static int writable_dir(const char *d) {
  char p[1100]; snprintf(p, sizeof p, "%s", d);
  for (char *s = p + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0755); *s = '/'; } mkdir(p, 0755);
  struct stat st; if (stat(d, &st) || !S_ISDIR(st.st_mode)) return 0;
  snprintf(p, sizeof p, "%s/.w%d", d, (int)getpid()); int fd = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0600); if (fd < 0) return 0;
  close(fd); unlink(p); return 1;
}
void plat_pre_init(const char *appId) {
  { char lp[256]; snprintf(lp, sizeof lp, "/tmp/%s.log", appId); FILE *f = freopen(lp, "w", stderr); /* the app's log, readable over ssh */
    if (!f) { snprintf(lp, sizeof lp, "/tmp/%s.%d.log", appId, (int)getuid()); f = freopen(lp, "w", stderr); } if (f) fchmod(fileno(f), 0600); /* /tmp is shared by every app: the log is ours alone */ /* /tmp is shared and sticky: a log left by another user (a root run) cannot be taken over */
    if (f) setvbuf(stderr, NULL, _IOLBF, 0); }
  setenv("APPID", appId, 0); setenv("LS2_APPID", appId, 0);
  setenv("SDL_VIDEODRIVER", "wayland", 0);
  if (!getenv("XDG_RUNTIME_DIR")) setenv("XDG_RUNTIME_DIR", "/tmp/xdg", 1);
  SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_BACK, "true");
  SDL_SetHint(SDL_HINT_WEBOS_ACCESS_POLICY_KEYS_EXIT, "true");
  char *base = SDL_GetBasePath(); /* from /proc/self/exe: inside the jail, the jail's own path to the app */
  snprintf(assetDir, sizeof assetDir, "%sassets", base ? base : "./");
  /* the app's writable folder, kept across updates where the install allows it. The first that takes a file:
     - the one a rooted TV has always used (the app runs as root there): its data stays;
     - developer mode (ares-install, jailed as a plain user): LG's jail mounts /media/developer read-write and
       makes it the home, but the folders under apps/ belong to root;
     - the Homebrew Channel's jail mounts /media/internal read-write instead;
     - beside the binary (writable from webOS 4 on, emptied by every update);
     - /tmp, RAM: the settings and the sign-in last until the TV restarts */
  char cands[5][1024]; int nc = 0;
  snprintf(cands[nc++], 1024, "/media/developer/apps/usr/palm/data/%s", appId);
  snprintf(cands[nc++], 1024, "/media/developer/.%s", appId);
  snprintf(cands[nc++], 1024, "/media/internal/.%s", appId);
  if (base) snprintf(cands[nc++], 1024, "%sdata", base);
  snprintf(cands[nc++], 1024, "/tmp/%s", appId);
  if (base) SDL_free(base);
  dataDir[0] = 0; char skipped[600] = ""; size_t sk = 0;
  for (int i = 0; i < nc && !dataDir[0]; i++) {
    if (writable_dir(cands[i])) snprintf(dataDir, sizeof dataDir, "%s", cands[i]);
    else if (sk < sizeof skipped) sk += snprintf(skipped + sk, sizeof skipped - sk, " %s (%s)", cands[i], strerror(errno)); }
  if (!dataDir[0]) snprintf(dataDir, sizeof dataDir, "/tmp/%s", appId);
  fprintf(stderr, "[store] data in %s (uid %d)%s%s\n", dataDir, (int)getuid(), skipped[0] ? "; not usable:" : "", skipped);
  if (!strncmp(dataDir, "/tmp/", 5)) fprintf(stderr, "[store] warning: /tmp is RAM, the settings and the sign-in are lost when the TV restarts\n");
  if (geteuid() == 0) umask(0); /* started as root (a development run by hand): what it writes stays writable for the app as the TV runs it */
  applog_start(dataDir); /* /tmp/<appid>.log keeps every line as before; the kept log (for Share logs) gets them scrubbed */
  /* the device, for logs */
  FILE *f = fopen("/var/run/nyx/os_info.json", "r"); char buf[8192] = ""; if (f) { size_t n = fread(buf, 1, sizeof buf - 1, f); buf[n] = 0; fclose(f); }
  const char *r = strstr(buf, "\"webos_release\""); char rel[32] = "?";
  if (r) { r = strchr(r + 15, '"'); if (r) { r++; size_t k = 0; while (*r && *r != '"' && k + 1 < sizeof rel) rel[k++] = *r++; rel[k] = 0; } }
  snprintf(devName, sizeof devName, "LG webOS %s", rel);
}
void plat_post_window(SDL_Window *w) { (void)w; }
const char *plat_asset_dir(void) { return assetDir; }
const char *plat_data_dir(void) { return dataDir; }
void plat_window_size(int *w, int *h, Uint32 *flags) { *w = 1920; *h = 1080; *flags = SDL_WINDOW_OPENGL; /* measured on a 43LK5900 (webOS 4.4): with SDL_WINDOW_FULLSCREEN the compositor hands back a 1280x720 surface; without it, 1920x1080 */
  /* webOS 3 (its SDL 2.0.2 / 2.0.4 and older compositor): a full-screen window, as apps known to start there ask for; a
     plain one was answered with the launcher's white screen and nothing else. The drawing follows whatever surface
     comes back (1280x720 included) */
  { int major = 0; const char *v = strstr(devName, "webOS "); if (v) major = atoi(v + 6); if (major > 0 && major < 4) { *flags |= SDL_WINDOW_FULLSCREEN; fprintf(stderr, "[start] webOS %d: a full-screen window\n", major); } }
  const char *v = getenv("SB_WIN"); if (v) { int a, b, f; if (sscanf(v, "%dx%d:%d", &a, &b, &f) == 3) { *w = a; *h = b; *flags = SDL_WINDOW_OPENGL | (f & 1 ? SDL_WINDOW_FULLSCREEN : 0) | (f & 2 ? SDL_WINDOW_ALLOW_HIGHDPI : 0) | (f & 4 ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0); } } /* SB_WIN=3840x2160:2 to try other surface requests */ }
int plat_map_key(const SDL_KeyboardEvent *e) {
  switch ((int)e->keysym.scancode) {
    case SDL_WEBOS_SCANCODE_BACK: return K_BACK;
    case SDL_WEBOS_SCANCODE_RED: return K_RED; case SDL_WEBOS_SCANCODE_GREEN: return K_GREEN;
    case SDL_WEBOS_SCANCODE_YELLOW: return K_YELLOW; case SDL_WEBOS_SCANCODE_BLUE: return K_BLUE;
    case SDL_WEBOS_SCANCODE_CH_UP: return K_CH_UP; case SDL_WEBOS_SCANCODE_CH_DOWN: return K_CH_DOWN;
    case SDL_WEBOS_SCANCODE_CURSOR_SHOW: return K_CURSOR_SHOW; case SDL_WEBOS_SCANCODE_CURSOR_HIDE: return K_CURSOR_HIDE;
    case SDL_WEBOS_SCANCODE_EXIT: return K_EXIT;
    case 483: case SDL_SCANCODE_MENU: return K_INFO; /* (LG's Info key: the code between Back and the pointer's; a key not known here is named in the log below) */
    /* media keys come through SDL's Linux table: Play (web 415, KEY_PLAY) and the single play/pause key (10252,
       KEY_PLAYPAUSE) both arrive as AUDIOPLAY and cannot be told apart, so it toggles (Play on a paused film plays,
       as 415 does); Pause (19, KEY_PAUSE) is PAUSE */
    case SDL_SCANCODE_AUDIOPLAY: return K_PLAYPAUSE;
    case SDL_SCANCODE_PAUSE: return K_PAUSE;
    case SDL_SCANCODE_AUDIOSTOP: case SDL_SCANCODE_STOP: return K_STOP;
    case SDL_SCANCODE_AUDIOREWIND: return K_REW;
    case SDL_SCANCODE_AUDIOFASTFORWARD: return K_FF;
    /* LG's own SDL gives some remote buttons scancodes of its own, past SDL's range, with no keycode (sym 0), so they
       arrived here unknown and did nothing. Measured on a webOS 4.5 set's libSDL2 (PlexNative's key table): the
       separate Play button 450 (evdev KEY_PLAY; Pause beside it is SDL's PAUSE above, which is why Pause worked and
       Play did not on a webOS 6.5 Magic Remote, #29 / #75), fast-forward 451 and rewind 452, and the channel rocker
       300 / 301 (evdev KEY_CHANNELUP / DOWN; the header's 480 / 481 kept for the sets that send those) */
    case 450: return K_PLAY;
    case 451: return K_FF; case 452: return K_REW;
    case 300: return K_CH_UP; case 301: return K_CH_DOWN;
    default: break;
  }
  switch (e->keysym.sym) {
    case SDLK_LEFT: return K_LEFT; case SDLK_RIGHT: return K_RIGHT; case SDLK_UP: return K_UP; case SDLK_DOWN: return K_DOWN;
    case SDLK_RETURN: case SDLK_KP_ENTER: case SDLK_SELECT: return K_OK;
    case SDLK_AC_BACK: case SDLK_ESCAPE: return K_BACK;
    case SDLK_AUDIOPLAY: return K_PLAYPAUSE; case SDLK_AUDIOSTOP: return K_STOP;
    case SDLK_AUDIOREWIND: return K_REW; case SDLK_AUDIOFASTFORWARD: return K_FF;
    case SDLK_PAUSE: return K_PAUSE;
    default: break;
  }
  if (e->type == SDL_KEYDOWN) fprintf(stderr, "[key] a key not known here: scancode %d, sym %d\n", (int)e->keysym.scancode, (int)e->keysym.sym); /* (a remote's new key named, to be mapped) */
  return K_NONE;
}
const char *plat_device_name(void) { return devName; }

int plat_text_input(void) { return 0; } /* the remote has no keyboard: the app draws one */

#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
void plat_thread_background(int nice) { setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), nice); } /* per thread on Linux */
int plat_mem_total_mb(void) {
  FILE *f = fopen("/proc/meminfo", "r"); if (!f) return 0;
  char line[128]; long kb = 0; while (fgets(line, sizeof line, f)) if (sscanf(line, "MemTotal: %ld kB", &kb) == 1) break;
  fclose(f); return (int)(kb / 1024);
}
/* the TV sends the app to the back for another app, the home launcher or the screen saver, and a relaunch
   (its icon picked while it runs) brings the same process back: the window loses and regains its focus,
   with the app-level events where SDL gives them. Only a return after a leave counts, so the first focus at
   start is not a resume */
int plat_lifecycle(const SDL_Event *e) {
  static int away;
  int in = 0, out = 0;
  if (e->type == SDL_APP_WILLENTERBACKGROUND || e->type == SDL_APP_DIDENTERBACKGROUND) out = 1;
  else if (e->type == SDL_APP_WILLENTERFOREGROUND || e->type == SDL_APP_DIDENTERFOREGROUND) in = 1;
  else if (e->type == SDL_WINDOWEVENT) switch (e->window.event) {
    case SDL_WINDOWEVENT_FOCUS_LOST: case SDL_WINDOWEVENT_HIDDEN: case SDL_WINDOWEVENT_MINIMIZED: out = 1; break;
    case SDL_WINDOWEVENT_FOCUS_GAINED: case SDL_WINDOWEVENT_SHOWN: case SDL_WINDOWEVENT_RESTORED: in = 1; break;
    default: break; }
  if (out) { if (!away) fprintf(stderr, "[life] to the back (%d/%d)\n", e->type, e->type == SDL_WINDOWEVENT ? e->window.event : 0); away = 1; return -1; }
  if (in && away) { away = 0; fprintf(stderr, "[life] back in front (%d/%d)\n", e->type, e->type == SDL_WINDOWEVENT ? e->window.event : 0); return 1; }
  return 0;
}
/* Settings > Language "Auto": the TV's UI language, from its settings service, as the system apps read it */
const char *plat_ui_locale(void) {
  static char loc[24]; static int asked;
  if (asked) return loc[0] ? loc : NULL; asked = 1;
  char *r = plat_luna_call("luna://com.webos.settingsservice/getSystemSettings", "{\"keys\":[\"localeInfo\"]}", 1500);
  cJSON *j = r ? cJSON_Parse(r) : NULL; free(r);
  cJSON *u = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(j, "settings"), "localeInfo"), "locales"), "UI");
  if (cJSON_IsString(u) && u->valuestring) snprintf(loc, sizeof loc, "%s", u->valuestring);
  cJSON_Delete(j);
  if (!loc[0]) { /* refused or silent: what the TV's SDL reports, when it has the call (SDL 2.0.14 on) */
    SDL_Locale *(*pref)(void) = NULL; *(void **)(&pref) = dlsym(RTLD_DEFAULT, "SDL_GetPreferredLocales");
    SDL_Locale *l = pref ? pref() : NULL;
    if (l && l[0].language && strcmp(l[0].language, "C") && strcmp(l[0].language, "POSIX")) snprintf(loc, sizeof loc, "%s%s%s", l[0].language, l[0].country ? "-" : "", l[0].country ? l[0].country : "");
    if (l) SDL_free(l);
    if (loc[0]) fprintf(stderr, "[i18n] TV language from SDL: %s\n", loc); }
  fprintf(stderr, "[i18n] TV language: %s\n", loc[0] ? loc : "(no answer)");
  return loc[0] ? loc : NULL;
}
/* the TV's own pointer, shown or hidden with the TV's SDL call for it (SDL_webOSCursorVisibility), looked up as the
   app runs: a TV without it keeps its pointer to itself (it sleeps on its own, its 485 notice puts the app's away).
   Never SDL_ShowCursor(SDL_DISABLE): on webOS 4.5 (SDL 2.0.4, 2.0.5) the hidden pointer sent no movement, the only
   thing that showed it again (#89) */
static SDL_bool (*cursorVis)(SDL_bool); static int cursorLooked;
int plat_pointer_can_hide(void) {
  if (!cursorLooked) { cursorLooked = 1; void *me = dlopen(NULL, RTLD_NOW); if (me) *(void **)(&cursorVis) = dlsym(me, "SDL_webOSCursorVisibility");
    fprintf(stderr, "[ptr] the TV's pointer call: %s\n", cursorVis ? "there" : "not on this TV (the TV's pointer sleeps on its own)"); }
  return cursorVis != NULL; }
void plat_pointer_visible(int on) { static int last = -1;
  if (!plat_pointer_can_hide()) return; cursorVis(on ? SDL_TRUE : SDL_FALSE);
  if (on != last) { last = on; fprintf(stderr, "[ptr] %s\n", on ? "shown" : "hidden"); } } /* (logged on a change: a hand moving during a film asks it again every second) */
/* the TV's SDL knows the panel without a system service (a refused systemproperty call leaves 4K sets at 1080p) */
int plat_panel_lines(void) {
  SDL_bool (*res)(int *, int *) = NULL; *(void **)(&res) = dlsym(RTLD_DEFAULT, "SDL_webOSGetPanelResolution");
  int w = 0, h = 0; if (!res || !res(&w, &h)) return 0;
  return h;
}

/* the TV's family for the loading lines (core/waitlines): OLED when its model code starts with it, QNED or NanoCell
   (NANO) when the code holds them, else "" (the plain LG lines; no guessing). Asked once, in the background (a system
   call can take seconds): "" until it answers. */
#include <pthread.h>
#include <ctype.h>
static char wbrand[16]; static volatile int wbrandDone;
/* the model's year from LG's codes (0 when not sure): OLED65C5.. (the digit after the series letters: 1-7 = 2021-27,
   8 / 9 = 2018 / 19), and for the LED lines the letter LG gives each year (UA / QNED..A / NANO..A 2025, UT / ..T 2024,
   UR / ..R 2023, UQ / ..Q 2022, UP / ..P 2021) */
static volatile int wyear;
static int letter_year(char c) { return c == 'A' ? 2025 : c == 'T' ? 2024 : c == 'R' ? 2023 : c == 'Q' ? 2022 : c == 'P' ? 2021 : 0; }
static int model_year(const char *m) {
  if (!strncmp(m, "OLED", 4)) { const char *p = m + 4; while (isdigit((unsigned char)*p)) p++; int nl = 0; while (isalpha((unsigned char)*p) && nl < 3) { p++; nl++; }
    if (!nl || !isdigit((unsigned char)*p)) return 0; int d = *p - '0'; return d >= 1 && d <= 7 ? 2020 + d : d == 8 ? 2018 : d == 9 ? 2019 : 0; }
  const char *q = strstr(m, "QNED"); if (!q) q = strstr(m, "NANO");
  if (q) { q += 4; if (isdigit((unsigned char)q[0]) && isdigit((unsigned char)q[1])) return letter_year(q[2]); return 0; }
  const char *p = m; while (isdigit((unsigned char)*p)) p++; if (p > m && p[0] == 'U') return letter_year(p[1]);
  return 0; }
static void *wbrand_ask(void *a) { (void)a;
  char *r = plat_luna_call("luna://com.webos.service.tv.systemproperty/getSystemInfo", "{\"keys\":[\"modelName\"]}", 4000); char model[64] = "";
  const char *m = r ? strstr(r, "\"modelName\"") : NULL; if (m && (m = strchr(m + 11, ':')) && (m = strchr(m, '"'))) { m++; size_t k = 0; while (*m && *m != '"' && k + 1 < sizeof model) model[k++] = (char)toupper((unsigned char)*m++); model[k] = 0; }
  const char *b = !strncmp(model, "OLED", 4) ? "OLED" : strstr(model, "QNED") ? "QNED" : strstr(model, "NANO") ? "NanoCell" : "";
  snprintf(wbrand, sizeof wbrand, "%s", b); wyear = model_year(model); fprintf(stderr, "[brand] model \"%s\": %s%s\n", model, *b ? b : "the plain LG lines", wyear ? "" : ", its year unknown"); if (wyear) fprintf(stderr, "[brand] a %d set\n", wyear); free(r); wbrandDone = 1; return NULL; }
const char *plat_wait_brand(void) { static int asked; if (!asked) { asked = 1; pthread_t t; if (!pthread_create(&t, NULL, wbrand_ask, NULL)) pthread_detach(t); } return wbrandDone ? wbrand : ""; }
int plat_tv_year(void) { plat_wait_brand(); return wbrandDone ? wyear : 0; } /* (#43: asked with the brand, in the background; 0 until it answers) */
