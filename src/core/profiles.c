/* Profiles: the shared half (see profiles.h). The list lives in state.json under "profiles" only once a second
   profile exists: { "acct", "ctr", "active", "ask", "list":[records] }. Each extra profile's own keys live in
   profile-<pacct>-<id>.json beside it, read only while it is in use. */
#include "core/profiles.h"
#include "core/store.h"
#include "platform/plat.h"
#include "sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <pthread.h>
#include <unistd.h>

static char pacct[12];
static Profile pr[16]; static int npr;   /* every record, deleted ones too */
static int live[16], nlive;              /* indexes of the ones not deleted, in their order */
static unsigned listHash;

static cJSON *pl(void) { cJSON *p = store_root_node("profiles"); return cJSON_IsObject(p) ? p : NULL; }
static const char *pjs(const cJSON *o, const char *k, const char *d) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k); return cJSON_IsString(v) && v->valuestring ? v->valuestring : d; }
static double pjn(const cJSON *o, const char *k, double d) { const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k); return cJSON_IsNumber(v) ? v->valuedouble : d; }

const char *profiles_device(void) { static char dev[12]; const char *c = store_root_get("castId", ""); /* (read each time: one lookup) */
  if (strlen(c) >= 8) { snprintf(dev, sizeof dev, "%.8s", c); return dev; }
  if (!dev[0]) snprintf(dev, sizeof dev, "dev00000"); return dev; }

#include "core/sbrand.h"
static int rnd(unsigned char *b, size_t n) { return sb_random(b, n); } /* (the system's source only: without it, no new id and no lock code) */

static void rec_from(Profile *p, const cJSON *o) { memset(p, 0, sizeof *p);
  snprintf(p->id, sizeof p->id, "%s", pjs(o, "id", "")); snprintf(p->name, sizeof p->name, "%s", pjs(o, "name", "")); snprintf(p->by, sizeof p->by, "%s", pjs(o, "by", ""));
  const cJSON *f = cJSON_GetObjectItemCaseSensitive(o, "face"); p->seed = (unsigned)pjn(f, "s", 0); p->pal = (int)pjn(f, "p", 0);
  snprintf(p->pin, sizeof p->pin, "%s", pjs(o, "pin", "")); p->ord = (int)pjn(o, "ord", 0); p->del = (int)pjn(o, "del", 0); p->kids = (int)pjn(o, "kids", 0); p->r = (long long)pjn(o, "r", 0); }
static cJSON *rec_json(const Profile *p) { cJSON *o = cJSON_CreateObject(); cJSON_AddStringToObject(o, "id", p->id); cJSON_AddStringToObject(o, "name", p->name);
  cJSON *f = cJSON_AddObjectToObject(o, "face"); cJSON_AddNumberToObject(f, "s", (double)p->seed); cJSON_AddNumberToObject(f, "p", p->pal);
  if (p->pin[0]) cJSON_AddStringToObject(o, "pin", p->pin); cJSON_AddNumberToObject(o, "ord", p->ord); cJSON_AddNumberToObject(o, "r", (double)p->r); cJSON_AddStringToObject(o, "by", p->by);
  if (p->del) cJSON_AddNumberToObject(o, "del", 1); if (p->kids) cJSON_AddNumberToObject(o, "kids", 1); return o; }
static int ord_cmp(const void *a, const void *b) { const Profile *x = &pr[*(const int *)a], *y = &pr[*(const int *)b]; if (!strcmp(x->id, PROF_MAIN)) return -1; if (!strcmp(y->id, PROF_MAIN)) return 1; return x->ord != y->ord ? x->ord - y->ord : strcmp(x->id, y->id); }
static void reread(void) { npr = nlive = 0; cJSON *p = pl(); const cJSON *l = p ? cJSON_GetObjectItemCaseSensitive(p, "list") : NULL, *e;
  if (cJSON_IsArray(l)) cJSON_ArrayForEach(e, l) if (npr < 16) { rec_from(&pr[npr], e); if (pr[npr].id[0]) npr++; }
  for (int i = 0; i < npr; i++) if (!pr[i].del) live[nlive++] = i; qsort(live, (size_t)nlive, sizeof *live, ord_cmp);
  if (nlive > PROF_MAX) { static int warned; if (!warned++) fprintf(stderr, "[profiles] %d on the account: the first %d shown (two devices added at once); the rest come back when one goes\n", nlive, PROF_MAX); nlive = PROF_MAX; } /* (5 an account across every device: the same 5 everywhere, main and then the order they were made in; none deleted for it) */
  unsigned h = 2166136261u; char *t = p ? cJSON_PrintUnformatted(cJSON_GetObjectItemCaseSensitive(p, "list")) : NULL; for (const char *c = t ? t : ""; *c; c++) h = (h ^ (unsigned char)*c) * 16777619u; free(t); listHash = h; }
static void save(void) { cJSON *p = pl(); if (!p) return; cJSON *l = cJSON_CreateArray(); for (int i = 0; i < npr; i++) cJSON_AddItemToArray(l, rec_json(&pr[i]));
  cJSON_DeleteItemFromObjectCaseSensitive(p, "list"); cJSON_AddItemToObject(p, "list", l); store_root_set_node("profiles", p); reread(); }

long long profiles_next_rev(void) { cJSON *p = pl(); long long c = p ? (long long)pjn(p, "ctr", 0) : 0; c++; if (p) { cJSON_DeleteItemFromObjectCaseSensitive(p, "ctr"); cJSON_AddNumberToObject(p, "ctr", (double)c); } return c; }
void profiles_saw_rev(long long r) { cJSON *p = pl(); if (!p || (long long)pjn(p, "ctr", 0) >= r) return; cJSON_DeleteItemFromObjectCaseSensitive(p, "ctr"); cJSON_AddNumberToObject(p, "ctr", (double)r); }

int profiles_count(void) { return nlive ? nlive : 1; }
int profiles_on(void) { return nlive >= 1; } /* (the owner, 2026-11-18: like Netflix, every account has its profiles, one at least) */
const Profile *profiles_at(int i) { static Profile mainOnly; if (!nlive) { if (i) return NULL; memset(&mainOnly, 0, sizeof mainOnly); snprintf(mainOnly.id, sizeof mainOnly.id, PROF_MAIN); return &mainOnly; } return i >= 0 && i < nlive ? &pr[live[i]] : NULL; }
const Profile *profiles_get(const char *id) { if (!id) return NULL; for (int i = 0; i < npr; i++) if (!strcmp(pr[i].id, id)) return &pr[i]; return !strcmp(id, PROF_MAIN) ? profiles_at(0) : NULL; }
static Profile *rec(const char *id) { for (int i = 0; i < npr; i++) if (!strcmp(pr[i].id, id)) return &pr[i]; return NULL; }
const char *profiles_active(void) { cJSON *p = pl(); const char *a = p ? pjs(p, "active", PROF_MAIN) : PROF_MAIN; const Profile *r = profiles_get(a); return r && !r->del ? a : PROF_MAIN; }
int profiles_is_main(void) { return !strcmp(profiles_active(), PROF_MAIN); }
int profiles_ask_at_start(void) { cJSON *p = pl(); return p ? strcmp(pjs(p, "ask", "true"), "false") != 0 : 0; }
void profiles_set_ask_at_start(int on) { cJSON *p = pl(); if (!p) return; cJSON_DeleteItemFromObjectCaseSensitive(p, "ask"); cJSON_AddStringToObject(p, "ask", on ? "true" : "false"); store_root_set_node("profiles", p); }

const char *profiles_file_of(const char *id, char *out, size_t cap) { snprintf(out, cap, "%s/profile-%s-%s.json", store_data_dir(), pacct[0] ? pacct : "none", id); return out; }
static void file_for(const char *base, const char *a, char *out, size_t cap) {
  if (!strcmp(a, PROF_MAIN)) { snprintf(out, cap, "%s", base); return; }
  const char *dot = strrchr(base, '.'), *sl = strrchr(base, '/'); if (!dot || (sl && dot < sl)) { snprintf(out, cap, "%s-%s", base, a); return; }
  snprintf(out, cap, "%.*s-%s%s", (int)(dot - base), base, a, dot); }
void profiles_person_file(const char *base, char *out, size_t cap) { file_for(base, profiles_active(), out, cap); }
/* the files beside the store that are a person's (their Trakt link and marks): gone with the person */
static const char *const PFILES[] = { "trakt.auth", "trakt-watched.json", NULL };
static void person_files_remove(const char *id) { if (!id || !strcmp(id, PROF_MAIN)) return;
  for (int i = 0; PFILES[i]; i++) { char nm[200], f[1400]; file_for(PFILES[i], id, nm, sizeof nm); snprintf(f, sizeof f, "%s/%s", store_data_dir(), nm); store_remove_file(f); } }

/* ---- the lock: a salted hash, a soft lock ---- */
static void hexs(const unsigned char *b, size_t n, char *o) { static const char *h = "0123456789abcdef"; for (size_t i = 0; i < n; i++) { o[i * 2] = h[b[i] >> 4]; o[i * 2 + 1] = h[b[i] & 15]; } o[n * 2] = 0; }
static void pin_hash(const char *salt, const char *pin, char *out) { SHA256_CTX c; unsigned char d[32]; sha256_init(&c); sha256_update(&c, (const unsigned char *)salt, strlen(salt)); sha256_update(&c, (const unsigned char *)"|", 1); sha256_update(&c, (const unsigned char *)pin, strlen(pin)); sha256_final(&c, d); hexs(d, 16, out); }
static int pin_ok_form(const char *p) { if (!p || strlen(p) != 4) return 0; for (int i = 0; i < 4; i++) if (p[i] < '0' || p[i] > '9') return 0; return 1; }
int profiles_locked(const char *id) { const Profile *p = profiles_get(id); return p && p->pin[0]; }
int profiles_check_pin(const char *id, const char *pin4) { const Profile *p = profiles_get(id); if (!p || !p->pin[0]) return 1; if (!pin_ok_form(pin4)) return 0;
  const char *d = strchr(p->pin, '$'); if (!d) return 0; char salt[40]; snprintf(salt, sizeof salt, "%.*s", (int)(d - p->pin), p->pin); char h[40]; pin_hash(salt, pin4, h); return !strcmp(h, d + 1); }
static int wrongN; static double closedUntil;
static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
double profiles_pin_wait(void) { double w = closedUntil - now_s(); return w > 0 ? w : 0; }
void profiles_pin_wrong(void) { if (++wrongN >= 5) { wrongN = 0; closedUntil = now_s() + 30; } }
void profiles_pin_right(void) { wrongN = 0; }

/* ---- changes made here ---- */
static int name_ok(const char *n) { size_t l = n ? strlen(n) : 0; if (!l || l > 60) return 0; { int seen = 0; for (const char *c = n; *c; c++) if (!(*c == ' ' || *c == '\t' || (unsigned char)*c < 0x20)) seen = 1; if (!seen) return 0; } /* (blank: refused) */ size_t cps = 0; for (const char *c = n; *c; c++) if (((unsigned char)*c & 0xc0) != 0x80) cps++; return cps >= 1 && cps <= PROF_NAME_MAX; }
/* a name cut to PROF_NAME_MAX characters (whole characters: never half of one) */
void profiles_short(const char *in, char *out, size_t cap) { size_t i = 0, n = 0; if (!cap) return; while (in && in[i]) { if (((unsigned char)in[i] & 0xc0) != 0x80) { if (n == PROF_NAME_MAX) break; n++; } i++; } if (i >= cap) i = cap - 1; while (i && ((unsigned char)in[i] & 0xc0) == 0x80) i--; memcpy(out, in ? in : "", i); out[i] = 0; }
static void stamp(Profile *p) { p->r = profiles_next_rev(); snprintf(p->by, sizeof p->by, "%s", profiles_device()); }
/* the first extra profile: the list made, main's record in it (named from the account, as on the account's page) */
static void list_begin(void) { if (pl()) return; cJSON *p = cJSON_CreateObject(); cJSON_AddStringToObject(p, "acct", pacct); cJSON_AddNumberToObject(p, "ctr", 0); cJSON_AddStringToObject(p, "active", PROF_MAIN); cJSON_AddItemToObject(p, "list", cJSON_CreateArray());
  store_root_set_node("profiles", p); reread();
  Profile m; memset(&m, 0, sizeof m); snprintf(m.id, sizeof m.id, PROF_MAIN); const cJSON *u = store_root_node("user"); const char *e = pjs(u, "email", ""); const char *fn = pjs(u, "fullname", "");
  { char t[64]; if (*fn) snprintf(t, sizeof t, "%.*s", (int)strcspn(fn, " "), fn); /* (a full name: its first word) */ else { size_t k = strcspn(e, "@"); if (k > 60) k = 60; snprintf(t, sizeof t, "%.*s", (int)k, e); if (t[0] >= 'a' && t[0] <= 'z') t[0] -= 32; } /* (the email: what is before the @) */
    profiles_short(t, m.name, sizeof m.name); }
  if (!m.name[0]) snprintf(m.name, sizeof m.name, "1"); m.seed = 0; m.pal = 0; /* (the cat on cream: the first character) */ stamp(&m); pr[npr++] = m; save(); }
int profiles_add(const char *name, unsigned seed, int pal, char *outId, size_t cap) {
  if (!name_ok(name) || profiles_count() >= PROF_MAX || npr >= 15) return 0;
  long long fb = store_free_bytes(); if (fb >= 0 && fb < 4LL * 1024 * 1024) { fprintf(stderr, "[profiles] not added: too little room\n"); return 0; }
  list_begin();
  Profile p; memset(&p, 0, sizeof p); static const char a32[] = "abcdefghijklmnopqrstuvwxyz234567";
  for (int tries = 0; tries < 20; tries++) { unsigned char b[8]; if (!rnd(b, 8)) return 0; for (int i = 0; i < 8; i++) p.id[i] = a32[b[i] & 31]; p.id[8] = 0; if (!rec(p.id) && strcmp(p.id, PROF_MAIN)) break; }
  snprintf(p.name, sizeof p.name, "%s", name); p.seed = seed; p.pal = ((pal % PROF_PALETTES) + PROF_PALETTES) % PROF_PALETTES; int mo = 0; for (int i = 0; i < npr; i++) if (pr[i].ord > mo) mo = pr[i].ord; p.ord = mo + 1; stamp(&p);
  /* its file: a copy of the preferences of the one in use (its language and subtitles right from the first second), an empty library */
  cJSON *t = cJSON_CreateObject(); const char *const *keys = NULL; (void)keys;
  static const char *const PREFS[] = { "seekStep", "bingeWatch", "enableNextVideo", "nextCard", "showChapters", "seekPreviews", "seekPreviewsWait", "sourceStart", "sourceFilter", "skipIntro", "aspectMode", "trailerPlace", "bgTrailer", "bgTrailerVol", "subsLang", "subsMode", "subtitleSize", "subsFont", "subsFontAr", "subsColor", "subsOutlineColor", "subsBgStyle", "subsBright", "subsPosPct", "subsPosition", "subsAssStyle", "defaultAudioTrack", "enableDefaultAudioTrack", "uiSound", "accent", "clockFormat", "spoilers", "ssDelay", "uiLang", "libSort", "homeLayout", "homeScale", "homeStyle", NULL };
  for (int i = 0; PREFS[i]; i++) { const char *v = store_kept(PREFS[i], NULL); /* (never a value the studio only previews) */ if (v) cJSON_AddStringToObject(t, PREFS[i], v); }
  { const cJSON *e; cJSON_ArrayForEach(e, store_tree(0)) if (e->string && !strncmp(e->string, "adOn_", 5) && cJSON_IsString(e)) cJSON_AddStringToObject(t, e->string, e->valuestring); } /* (its addons on and off as its maker's) */
  cJSON_AddStringToObject(t, "adOnFrom", profiles_active()); /* (made with them: no taking main's later) */
  char f[1200]; profiles_file_of(p.id, f, sizeof f); int ok = store_write_json(f, t); cJSON_Delete(t);
  if (!ok) { fprintf(stderr, "[profiles] not added: its file could not be written\n"); return 0; }
  pr[npr++] = p; save(); if (outId) snprintf(outId, cap, "%s", p.id); fprintf(stderr, "[profiles] added %s (%d now)\n", p.id, profiles_count()); return 1; }
int profiles_rename(const char *id, const char *name) { Profile *p = rec(id); if (!p || p->del || !name_ok(name)) return 0; if (!strcmp(p->name, name)) return 1; snprintf(p->name, sizeof p->name, "%s", name); stamp(p); save(); return 1; }
int profiles_set_face(const char *id, unsigned seed, int pal) { Profile *p = rec(id); if (!p || p->del) return 0; p->seed = seed; p->pal = ((pal % PROF_PALETTES) + PROF_PALETTES) % PROF_PALETTES; stamp(p); save(); return 1; }
int profiles_set_pin(const char *id, const char *pin4) { Profile *p = rec(id); if (!p || p->del) return 0;
  if (!pin4) p->pin[0] = 0; else { if (!pin_ok_form(pin4)) return 0; unsigned char b[6]; if (!rnd(b, 6)) return 0; char salt[16]; hexs(b, 6, salt); char h[40]; pin_hash(salt, pin4, h); snprintf(p->pin, sizeof p->pin, "%s$%s", salt, h); }
  stamp(p); save(); fprintf(stderr, "[profiles] %s %s\n", id, pin4 ? "locked" : "unlocked"); return 1; }
static void use_main_now(void);
int profiles_delete(const char *id) { Profile *p = rec(id); if (!p || p->del || !strcmp(id, PROF_MAIN)) return 0;
  int wasActive = !strcmp(profiles_active(), id); if (wasActive) use_main_now();
  p->del = 1; p->name[0] = 0; p->pin[0] = 0; stamp(p); save();
  char f[1200]; profiles_file_of(id, f, sizeof f); store_remove_file(f); person_files_remove(id); fprintf(stderr, "[profiles] deleted %s\n", id); return 1; }

/* ---- switching ---- */
static void (*hooks[16])(void); static int nhooks;
void profiles_on_switch(void (*h)(void)) { if (nhooks < 16) hooks[nhooks++] = h; }
static struct { pthread_mutex_t mu; int busy, ready; char id[12]; cJSON *tree; } SWT = { .mu = PTHREAD_MUTEX_INITIALIZER };
static void set_active(const char *id) { cJSON *p = pl(); if (!p) return; cJSON_DeleteItemFromObjectCaseSensitive(p, "active"); cJSON_AddStringToObject(p, "active", id); store_root_set_node("profiles", p); }
static void run_hooks(void) { for (int i = 0; i < nhooks; i++) hooks[i](); }
static void use_main_now(void) { if (!store_person_on() && profiles_is_main()) return; store_person_attach(NULL, NULL); set_active(PROF_MAIN); fprintf(stderr, "[profiles] in use: main\n"); run_hooks(); }
static cJSON *read_person(const char *id) { char f[1200]; profiles_file_of(id, f, sizeof f); int bad = 0; cJSON *t = store_read_json(f, &bad); if (!t || !cJSON_IsObject(t)) { cJSON_Delete(t); t = cJSON_CreateObject(); } return t; } /* (absent or unreadable: an empty profile, never another person's data) */
static void *switch_run(void *a) { (void)a; plat_thread_background(5); char id[12]; pthread_mutex_lock(&SWT.mu); snprintf(id, sizeof id, "%s", SWT.id); pthread_mutex_unlock(&SWT.mu);
  store_writes_wait(); cJSON *t = read_person(id); /* (its file as last written: a switch away a moment ago queues that write, and a switch straight back read the file before it, losing what was just set) */ pthread_mutex_lock(&SWT.mu); SWT.tree = t; SWT.ready = 1; pthread_mutex_unlock(&SWT.mu); return NULL; }
int profiles_switching(void) { return SWT.busy; }
int profiles_use(const char *id) {
  const Profile *p = profiles_get(id); if (!p || p->del || SWT.busy) return 0;
  if (!strcmp(id, profiles_active()) && (store_person_on() == !!strcmp(id, PROF_MAIN))) return 1;
  if (!strcmp(id, PROF_MAIN)) { use_main_now(); return 1; }
  store_flush(); SWT.busy = 1; SWT.ready = 0; snprintf(SWT.id, sizeof SWT.id, "%s", id);
  pthread_t th; if (pthread_create(&th, NULL, switch_run, NULL)) { store_writes_wait(); SWT.tree = read_person(id); SWT.ready = 1; } else pthread_detach(th); return 1; }
void profiles_tick(void) { if (!SWT.busy) return; pthread_mutex_lock(&SWT.mu); int r = SWT.ready; cJSON *t = SWT.tree; SWT.tree = NULL; pthread_mutex_unlock(&SWT.mu); if (!r) return;
  SWT.busy = 0; SWT.ready = 0; const Profile *p = profiles_get(SWT.id); if (!p || p->del) { cJSON_Delete(t); use_main_now(); return; }
  char f[1200]; profiles_file_of(SWT.id, f, sizeof f);
  if (!cJSON_GetObjectItemCaseSensitive(t, "adOnFrom")) { int n = 0; const cJSON *e; /* addons on and off became a person's (2026-11-26): a profile made before, on its first use, starts with main's (the device's until then) */
    cJSON_ArrayForEach(e, store_tree(1)) if (e->string && !strncmp(e->string, "adOn_", 5) && cJSON_IsString(e) && !cJSON_GetObjectItemCaseSensitive(t, e->string)) { cJSON_AddStringToObject(t, e->string, e->valuestring); n++; }
    cJSON_AddStringToObject(t, "adOnFrom", PROF_MAIN); store_write_json(f, t); fprintf(stderr, "[profiles] %s: addons on and off taken from main (%d)\n", SWT.id, n); }
  store_person_attach(t, f); set_active(SWT.id); fprintf(stderr, "[profiles] in use: %s\n", SWT.id); run_hooks(); }

/* ---- the merge ---- */
int profiles_merge(const cJSON *list) { if (!cJSON_IsArray(list)) return 0; int ch = 0; const cJSON *e;
  cJSON_ArrayForEach(e, list) { Profile in; rec_from(&in, e); if (!in.id[0] || strlen(in.id) > 10) continue; profiles_saw_rev(in.r);
    if (!pl()) { if (!strcmp(in.id, PROF_MAIN) && cJSON_GetArraySize(list) < 2) continue; list_begin(); }
    Profile *l = rec(in.id);
    if (!l) { if (npr >= 15) continue; pr[npr++] = in; ch++; continue; }
    if (in.r > l->r || (in.r == l->r && strcmp(in.by, l->by) > 0)) { if (memcmp(l, &in, sizeof in)) { int gone = in.del && !l->del; *l = in; ch++;
        if (gone) { char f[1200]; profiles_file_of(in.id, f, sizeof f); if (!store_person_on() || strcmp(pjs(pl(), "active", ""), in.id)) store_remove_file(f); person_files_remove(in.id); } } } } /* (deleted elsewhere: its files go here too) */
  if (ch) { save(); const char *ra = pjs(pl(), "active", PROF_MAIN); const Profile *a = profiles_get(ra);
    if (store_person_on() && (!a || a->del)) { char was[12]; snprintf(was, sizeof was, "%s", ra); use_main_now(); char f[1200]; profiles_file_of(was, f, sizeof f); if (!a || a->del) store_remove_file(f); } /* (the one in use deleted elsewhere: main takes over) */
    fprintf(stderr, "[profiles] merged: %d changed\n", ch); }
  return ch; }
cJSON *profiles_list_json(void) { cJSON *l = cJSON_CreateArray(); for (int i = 0; i < npr; i++) cJSON_AddItemToArray(l, rec_json(&pr[i])); return l; }
unsigned profiles_list_hash(void) { return listHash; }

/* ---- accounts: parking ---- */
static void park_name(const char *a, char *out, size_t cap) { snprintf(out, cap, "%s/profiles-park-%s.json", store_data_dir(), a); }
void profiles_account_enter(const char *a) {
  snprintf(pacct, sizeof pacct, "%.8s", a ? a : "");
  cJSON *p = pl();
  if (p && strcmp(pjs(p, "acct", ""), pacct)) { fprintf(stderr, "[profiles] a list of another account at start: parked\n"); char was[12]; snprintf(was, sizeof was, "%s", pjs(p, "acct", "")); char keep[12]; snprintf(keep, sizeof keep, "%s", pacct); snprintf(pacct, sizeof pacct, "%s", was); profiles_account_leave(); snprintf(pacct, sizeof pacct, "%s", keep); p = NULL; }
  if (!p && pacct[0]) { char f[1200]; park_name(pacct, f, sizeof f); int bad = 0; cJSON *j = store_read_json(f, &bad);
    if (j && cJSON_IsObject(j)) { cJSON_DeleteItemFromObjectCaseSensitive(j, "parkedAt"); store_root_set_node("profiles", j); store_remove_file(f); fprintf(stderr, "[profiles] this account's profiles back\n"); } else cJSON_Delete(j);
    if (bad) { /* the parked list did not read: rebuilt from the profile files present, never reduced to main alone */
      DIR *d = opendir(store_data_dir()); struct dirent *de; char pre[40]; snprintf(pre, sizeof pre, "profile-%s-", pacct); size_t pl0 = strlen(pre);
      while (d && (de = readdir(d))) if (!strncmp(de->d_name, pre, pl0) && strstr(de->d_name, ".json") && !strstr(de->d_name, ".bad")) { char id[12]; snprintf(id, sizeof id, "%.*s", (int)(strcspn(de->d_name + pl0, ".")), de->d_name + pl0);
        list_begin(); if (!rec(id) && npr < 15) { Profile q; memset(&q, 0, sizeof q); snprintf(q.id, sizeof q.id, "%s", id); snprintf(q.name, sizeof q.name, "%d", npr + 1); q.seed = (unsigned)npr * 7919u; q.pal = npr % 12; q.ord = npr; stamp(&q); pr[npr++] = q; save(); } }
      if (d) closedir(d); } }
  reread();
  /* every account has its profiles: one made for it the first time (an existing user: their main, named from the account) */
  if (!pl() && pacct[0]) { list_begin(); fprintf(stderr, "[profiles] the account's first profile made\n"); }
  /* the person last in use, back (read now: a cold start, the splash covers it) */
  const char *act = profiles_active();
  /* a locked person never comes back by itself: the start is main's, and their code is asked when they are chosen (else
     Back on Who's watching, a phone's play or a home-screen card at the start left them in use without it) */
  if (strcmp(act, PROF_MAIN) && profiles_locked(act) && !profiles_locked(PROF_MAIN)) { fprintf(stderr, "[profiles] the person last in use is locked: the start is main's\n"); set_active(PROF_MAIN); act = PROF_MAIN; }
  if (strcmp(act, PROF_MAIN)) { char f[1200]; profiles_file_of(act, f, sizeof f); store_person_attach(read_person(act), f); fprintf(stderr, "[profiles] in use: %s\n", act); }
  else store_person_attach(NULL, NULL);
}
void profiles_account_leave(void) {
  cJSON *p = pl(); store_person_attach(NULL, NULL);
  if (p && pacct[0]) {
    cJSON *c = cJSON_Duplicate(p, 1); cJSON_DeleteItemFromObjectCaseSensitive(c, "active"); cJSON_AddStringToObject(c, "active", PROF_MAIN);
    { struct timespec tw; clock_gettime(CLOCK_REALTIME, &tw); static double lastAt; double at = tw.tv_sec + tw.tv_nsec / 1e9; if (at <= lastAt) at = lastAt + 0.001; lastAt = at; cJSON_AddNumberToObject(c, "parkedAt", at); } /* (to the millisecond, never two alike: the oldest is always the one parked first) */ char f[1200]; park_name(pacct, f, sizeof f); store_write_json(f, c); cJSON_Delete(c);
    fprintf(stderr, "[profiles] this account's profiles parked\n");
    /* two parked accounts at most: the oldest goes, with its profiles' files */
    for (;;) { DIR *d = opendir(store_data_dir()); struct dirent *de; int n = 0; double oldest = 0; char old[12] = "";
      while (d && (de = readdir(d))) { if (strncmp(de->d_name, "profiles-park-", 14) || !strstr(de->d_name, ".json")) continue; n++; char ff[1200]; snprintf(ff, sizeof ff, "%s/%s", store_data_dir(), de->d_name); cJSON *j = store_read_json(ff, NULL); double at = pjn(j, "parkedAt", 0); cJSON_Delete(j);
        if (!old[0] || at < oldest) { oldest = at; snprintf(old, sizeof old, "%.*s", (int)strcspn(de->d_name + 14, "."), de->d_name + 14); } }
      if (d) closedir(d); if (n <= 2 || !old[0]) break;
      char f2[1200]; park_name(old, f2, sizeof f2); unlink(f2); DIR *d2 = opendir(store_data_dir()); char pre[40]; snprintf(pre, sizeof pre, "profile-%s-", old);
      while (d2 && (de = readdir(d2))) if (!strncmp(de->d_name, pre, strlen(pre))) { char ff[1200]; snprintf(ff, sizeof ff, "%s/%s", store_data_dir(), de->d_name); unlink(ff);
        char pid[16]; snprintf(pid, sizeof pid, "%.*s", (int)strcspn(de->d_name + strlen(pre), "."), de->d_name + strlen(pre)); person_files_remove(pid); } /* (and their Trakt files) */
      if (d2) closedir(d2); fprintf(stderr, "[profiles] the oldest parked account's profiles let go\n"); } }
  store_root_remove("profiles"); npr = nlive = 0; listHash = 0; pacct[0] = 0;
}
