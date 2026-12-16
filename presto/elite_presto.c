// The Elite agent on the Presto: one implementation of the platform the player needs (the other is
// sim/, the development build). It is an app of rp2350-bbc-micro's (its src/common/app_api.h):
// built on its own and flashed into the app slot (presto/app/build.sh), or built into the firmware
// with this file and cplayer/ (presto/build.sh). Once per emulated frame, between frames: the
// player reads the BBC's main RAM, then the keys it holds go into the keyboard matrix. Nothing
// else of the machine is touched. Everything else it needs from the firmware (its log, the time,
// the turbo) comes through the app_api the firmware hands its init. It runs only on the interface
// versions and the machine it was built for (APP_API_VERSION, MACHINE_HOOK_VERSION; Master 128
// with MOS 3.20 or Model B with MOS 1.20).
//
// An emulator from before app_api.h (an older rp2350-bbc-micro) takes it the first way, through
// machine_hook.h's functions: the few lines at the end make the same calls from those.
// Commands (over USB "!agent ...", or the web page's buttons through POST /api/command; "player"
// works as well as "agent"):
//   player                       start or stop it (dual BBC package waits for five seconds of confirmed readiness)
//   player start | stop
//   player load <name>               a commander from the disc, when next docked
//   player mode efficient|curious   how it plays: straight for Elite, or seeing the galaxy
//   player fair on|off|hands     fair mode, with either: only what a human could see (hands: and a hand's limits) (docs/FAIR.md)
//   player log <0|1|2>           its USB log: STATUS lines only, + PLAYER (default), + DEBUG
//   player status                a line: rank, tally, play time, kills, deaths
//   player peek <hex> [n]        n bytes (up to 32) of the machine's RAM, as the player reads it
// The web page shows its panel (machine_program_json): progress to Elite, where it is, the totals.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if __has_include("app_api.h")
#include "app_api.h"
#define ELITE_HOOKS 0
#else
// (the first way: machine_hook.h's functions, the firmware's printf, time and turbo, below)
#include "pico/stdlib.h"
#include "machine_hook.h"
#include "machine_if.h"
#define ELITE_HOOKS 1
struct app_api {
    const struct machine_hook_io *io;
    void (*log)(const char *line);
    uint32_t (*time_us)(void);
    bool (*turbo_get)(void);
    void (*turbo_set)(bool on);
};
#endif
#include "player.h"
#include "keyq.h"
#include "drv.h"
#include "state.h"
#include "galaxy.h"
#include "docked.h"
#include "fair.h"
#include "wsp_pilot.h"
#include "wsp_dock.h"

#ifdef ELITE_DUAL_BBC
static bool ours, used_stick;   // release only controls the pilot used
#else
#ifndef ELITE_AUTOSTART
#define ELITE_AUTOSTART 2500        // frames: at most this (50 s) after boot or a reset, if the game never looked ready
#endif
#endif
static const struct app_api *s_api;
static const struct machine_hook_io *s_hook;
static uint32_t s_turbo_frames;     // (frames in our cruise turbo this minute)
static player_io_t s_io;
static bool s_on;
#ifndef ELITE_DUAL_BBC
static uint32_t s_boot_frames;
#endif
static uint32_t s_us_max, s_us_sum, s_n;
static uint32_t s_last_frame;
static int s_level = PLOG_INFO;
extern int g_curious;

// the totals, from the player's journal and status lines (it keeps playing; these only watch): for
// this career (this commander) and since boot. In RAM only: nothing is written to flash but what
// the game saves to its disc. A new career when the commander changes (someone starts a new one
// on the web page, say) or the tally falls without a death to explain it.
#define TOT_MAGIC 0x45414732u       // "EAG2"
typedef struct { uint32_t frames, kills, deaths, fights, pods, docks; } counts_t;
static struct {
    uint32_t magic;
    char name[8];                   // the agent's name (agent name ...)
    counts_t life, car;
    uint32_t careers, boots, resets;
    char cmdr[8];                   // this career's commander
    float best;                     // and the best tally it's had
} s_tot;
#define COUNT(f, n) (s_tot.life.f += (n), s_tot.car.f += (n))
static uint32_t s_saved_at, s_resets_seen, s_died_at;
static void save_totals(void) {}
// a line to the firmware's log (USB, and the web panel)
static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    static char line[200];      // (static: off the stack, under the deepest calls)
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    s_api->log(line);
}       // (nothing kept across a reboot: see above)
static bool cmdr_name(char out[8])
{
    // the commander's name in the game: 1 to 7 letters or digits, ended by a CR (anything else: not a
    // commander in play, so no career decision on it)
    int i = 0;
    for (; i < 7; i++) {
        uint8_t c = s_hook->ram[A_NAME + i];
        if (c == 13) break;
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return false;
        out[i] = (char) c;
    }
    out[i] = 0;
    return i > 0 && (i == 7 || s_hook->ram[A_NAME + i] == 13);
}
#define LOGN 8
static char s_log[LOGN][84];
static int s_logn;
static void remember(const char *s)
{
    snprintf(s_log[s_logn % LOGN], sizeof s_log[0], "%s", s);
    s_logn++;
}
static const char *rank_of(double t)
{
    // the combat ranks by kill tally (Elite's TALLY thresholds)
    return t >= 6400 ? "Elite" : t >= 2560 ? "Deadly" : t >= 512 ? "Dangerous" : t >= 128 ? "Competent" :
           t >= 64 ? "Above Average" : t >= 32 ? "Average" : t >= 16 ? "Poor" : t >= 8 ? "Mostly Harmless" : "Harmless";
}

static void key(int code, int down)
{
    s_hook->key((code >> 4) & 7, code & 15, down != 0);      // (the player's codes: row << 4 | column)
}
static void p_hold(void *ctx, const uint8_t *c, int n) { (void) ctx; keyq_hold(s_io.frame, c, n); }
static void p_tap(void *ctx, uint8_t c, int down, int up) { (void) ctx; keyq_tap(s_io.frame, c, (uint8_t) down, (uint8_t) up); }
static void p_log(void *ctx, int level, const char *s)
{
    (void) ctx;
    static const char *const TAG[] = {"STATUS", "PLAYER", "DEBUG"};
    if (level == PLOG_STATUS) {
        remember(s);
        if (!strncmp(s, "Escape pod launched", 19)) COUNT(pods, 1);
    }
    if (level <= s_level) say("%s %lu %s", TAG[level], (unsigned long) s_io.frame, s);
}
#ifdef ELITE_DUAL_BBC
static void p_analogue(void *ctx, int ch, uint16_t v) { (void) ctx; if (s_hook->analogue) { s_hook->analogue(ch, v); used_stick = true; } }
#else
static void p_analogue(void *ctx, int ch, uint16_t v) { (void) ctx; if (s_hook->analogue) s_hook->analogue(ch, v); }
#endif
static void p_note(void *ctx, const char *s)
{
    (void) ctx;
    const char *k;
    if (strstr(s, "\"fight_end\"")) { COUNT(fights, 1); if ((k = strstr(s, "\"kills\": "))) COUNT(kills, (uint32_t) atoi(k + 9)); }
    else if (strstr(s, "\"died\"")) { COUNT(deaths, 1); s_died_at = s_tot.life.frames; }
    else if (strstr(s, "\"docked\"")) {
        COUNT(docks, 1);
        if (s_tot.life.frames - s_saved_at >= 5 * 60 * 50) save_totals();     // (docked: at most every 5 minutes)
    }
    say("NOTE %lu %s", (unsigned long) s_io.frame, s);
}

// Elite loaded and at a screen the player starts from: its code in RAM (elite_ver.c) and a title or docked
static bool game_ready(const struct machine_hook_io *io)
{
    if (!elite_detect((int) io->model, io->ram)) return false;
    const uint8_t *m = io->ram;
    if (!m[A_QQ12]) return false;           // (not docked: no title, no station)
#ifdef ELITE_MODEL_B
    if (m[A_QQ11]) return false;            // Model B starts only at the title
#else
    if (m[A_QQ11]) return true;             // (docked, on a screen)
#endif
    if (g_ev.title_type[0]) return m[A_TYPE] == g_ev.title_type[0] || m[A_TYPE] == g_ev.title_type[1];
    return m[A_distaway] == 200 || m[A_distaway] == 100;
}

static void set_on(bool on)
{
    if (on == s_on) return;
    s_on = on;
    if (on) {
        memset(&s_io, 0, sizeof s_io);
        s_io.ram = s_hook->ram;
        s_io.machine = (int) s_hook->model;
        s_io.hold = p_hold, s_io.tap = p_tap, s_io.log = p_log, s_io.note = p_note, s_io.analogue = p_analogue;
        keyq_reset();
        { extern char g_name[8]; memcpy(g_name, s_tot.name, sizeof g_name); g_name[7] = 0; }     // (what it saves as)
        player_init(&s_io);
        s_us_max = s_us_sum = s_n = 0;
    } else {
        keyq_release(key);
#ifdef ELITE_DUAL_BBC
        if (used_stick) {
            s_hook->analogue(0, 0x8000);
            s_hook->analogue(1, 0x8000);
            used_stick = false;
        }
        if (ours) s_api->turbo_set(false);
        ours = false;
        g_load_name[0] = 0;
#endif
    }
    say("PLAYER %s", on ? "on" : "off");
}

#ifdef ELITE_DUAL_BBC
#include "app/dual/auto_start.h"
#endif

#ifndef ELITE_MODEL_B
// The stack's high-water mark: core 0's stack (SCRATCH_Y, 0x20081000-0x20082000) painted below where init runs, and
// the lowest word overwritten found once a minute, against the stack pointer at the frame's entry (the app's own use,
// what its header's stack_size promises)
#define STK_LO 0x20081000u
#define STK_HI 0x20082000u
#define STK_PAINT 0x5AC3A55Cu
static uint32_t s_frame_sp, s_stk_used;
static uint32_t sp_now(void) { uint32_t sp; __asm volatile ("mov %0, sp" : "=r" (sp)); return sp; }
static void stack_paint(void)
{
    uint32_t sp = sp_now();
    if (sp <= STK_LO || sp > STK_HI) return;
    for (volatile uint32_t *p = (volatile uint32_t *) STK_LO; (uint32_t) p < sp - 256; p++) *p = STK_PAINT;
}
static uint32_t stack_low(void)
{
    const volatile uint32_t *p = (const volatile uint32_t *) STK_LO;
    while ((uint32_t) p < STK_HI && *p == STK_PAINT) p++;
    return (uint32_t) p;
}

#endif
#if !ELITE_HOOKS
#if AI_VIEWER
#include "viewer.h"
#endif
#endif
static bool elite_init(const struct app_api *api)
{
    s_api = api;
#if !ELITE_HOOKS
    if (api->version < 1 || api->size < offsetof(struct app_api, ram) + sizeof api->ram + sizeof api->ram_size) return false;     // (no log to say it with)
#endif
    const struct machine_hook_io *io = api->io;
#ifdef ELITE_MODEL_B
    if (io->version != MACHINE_HOOK_VERSION || io->model != MACHINE_MODEL_BBC_B || io->mos != 120 || io->ram_size < 0x8000) {
        say("PLAYER not started: built for hook interface %d on a Model B (MOS 1.20), this is interface %lu, model %lu, MOS %lu",
#else
    if (io->version != MACHINE_HOOK_VERSION || io->model != MACHINE_MODEL_MASTER_128 || io->mos != 320 || io->ram_size < 0x8000) {
        say("PLAYER not started: built for hook interface %d on a Master 128 (MOS 3.20), this is interface %lu, model %lu, MOS %lu",
#endif
            MACHINE_HOOK_VERSION, (unsigned long) io->version, (unsigned long) io->model, (unsigned long) io->mos);
        return false;
    }
    { extern int g_pilots; g_pilots = 1; }       // (every mode flies its own AI pilot models, as on the web page; "agent pilots off": the C rules)
    s_hook = io;
    memset(&s_tot, 0, sizeof s_tot);
    strcpy(s_tot.name, "JAMESON");      // (Elite's own: a new game is already it, so nothing to keep)
    s_tot.magic = TOT_MAGIC;
    s_tot.boots = 1;
    s_resets_seen = io->resets;
#ifndef ELITE_MODEL_B
    stack_paint();
#endif
#if GALAXY_PSRAM
    {   // (--fair: the planning tables in the PSRAM, or the SRAM doesn't hold it all)
        extern int galaxy_psram(void *(*alloc)(uint32_t));
        if (api->size < offsetof(struct app_api, psram_alloc) + sizeof api->psram_alloc || !api->psram_alloc || !galaxy_psram(api->psram_alloc)) {
            say("PLAYER fair mode needs newer firmware (v0.5 or later): no PSRAM for the planning tables");
            return false;
        }
    }
#endif
#if !ELITE_HOOKS && AI_VIEWER
    if (!viewer_init(api)) say("PLAYER no AI viewer on the panel: an older firmware, or no RAM for it");
#endif
    return true;
}

#if !ELITE_HOOKS
// (the log's i-th line kept, oldest first)
#if AI_VIEWER
static const char *view_log(int i) { int base = s_logn > LOGN ? s_logn - LOGN : 0; return s_log[(base + i) % LOGN]; }
#endif
static void hms(char *out, size_t n, uint32_t frames);
#endif
static void elite_frame(const struct machine_hook_io *io)
{
    if (io->resets != s_resets_seen) {
        s_tot.resets += io->resets - s_resets_seen;
        s_resets_seen = io->resets;
#ifdef ELITE_DUAL_BBC
        set_on(false);
        elite_forget();
        clear_candidate();
        g_load_name[0] = 0;
#else
        if (s_on) { set_on(false); s_boot_frames = 0; }
#endif
    }
#ifdef ELITE_DUAL_BBC
    try_auto_start(io);
#else
    // (started once Elite's ready, its code in RAM and a title screen or docked, ~12 s from boot, not a fixed 50 s, and
    // after its screen has played for 5 s on end. Another program never looks ready: it waits on)
    if (!s_on && s_boot_frames < ELITE_AUTOSTART) {
        static uint32_t ready_since;
        ++s_boot_frames;
        if (s_boot_frames % 25 == 0) { if (!game_ready(io)) ready_since = 0; else if (!ready_since) ready_since = s_boot_frames; }
        if (s_boot_frames == ELITE_AUTOSTART || (ready_since && s_boot_frames - ready_since >= 250)) {
            s_boot_frames = ELITE_AUTOSTART, ready_since = 0;
            set_on(true);
            // (its own commander from the save disc at the first dock, so a career goes on through a power-off or a
            // reset; none there, and the new game plays on)
            memcpy(g_load_name, s_tot.name, sizeof g_load_name - 1), g_load_name[sizeof g_load_name - 1] = 0;
        }
    }
#endif
#if !ELITE_HOOKS && AI_VIEWER
    if (viewer_due()) {         // (tapped to: read only, and at this top level, not on the player's stack)
        char t[16];
        hms(t, sizeof t, s_tot.car.frames);
        double ty = s_on && g_ev.id ? tally() : 0;
        viewer_info_t vi = {s_io.frame, t, rank_of(ty), ty, s_logn, view_log};
        if (s_logn > LOGN) vi.log_n = LOGN;
        viewer_draw(&vi);
    }
#endif
    if (!s_on) return;
    // (a reset: the frame count starts again, and the keys it held went with the old machine)
    if (io->frame < s_last_frame) keyq_reset();
    s_last_frame = io->frame;
#ifndef ELITE_MODEL_B
    s_frame_sp = sp_now();
#endif
    uint32_t t0 = s_api->time_us();
    player_frame();
    uint32_t us = s_api->time_us() - t0;
    // (curious: the dull cruise to the station fast-forwarded in turbo, back to real speed the moment a ship's about,
    // the station's near or we're docked; a turbo set by hand is left alone)
    {
#ifndef ELITE_DUAL_BBC
        static bool ours;
#endif
        bool want = player_dull_cruise() != 0;
        if (want && !ours && !s_api->turbo_get()) { s_api->turbo_set(true); ours = true; say("PLAYER turbo on (cruise)"); }
        else if (!want && ours) { s_api->turbo_set(false); ours = false; say("PLAYER turbo off"); }
        if (ours) s_turbo_frames++;
    }
    s_io.taps_done += (uint32_t) keyq_step(s_io.frame, key);
    s_io.frame++;
    COUNT(frames, 1);
    // whose career this is: checked every second, once a commander is in play
    char c[8];
    if (s_io.frame % 50 == 0 && g_ev.id && !title() && !dying() && is_docked() && cmdr_name(c)) {     // (docked: the commander's settled)
        float t = (float) tally();
        bool other = s_tot.cmdr[0] && strcmp(c, s_tot.cmdr) && !(strcmp(s_tot.cmdr, "JAMESON") == 0 && !strcmp(c, s_tot.name));
        bool fell = t < s_tot.best - 1 && s_tot.life.frames - s_died_at > 60 * 50;     // (not a reload after a death)
        if (!s_tot.cmdr[0] || other || fell) {
            if (s_tot.cmdr[0]) {
                char m[96];
                snprintf(m, sizeof m, "New career: %s, tally %.1f (was %s, best %.1f)", c, t, s_tot.cmdr, s_tot.best);
                remember(m);
                say("STATUS %lu %s", (unsigned long) s_io.frame, m);
            }
            memset(&s_tot.car, 0, sizeof s_tot.car);
            s_tot.careers++;
            s_tot.best = t;
            save_totals();
        }
        memcpy(s_tot.cmdr, c, sizeof c);
        if (t > s_tot.best) s_tot.best = t;
    }
    if (us > s_us_max) s_us_max = us;
    s_us_sum += us, s_n++;
    if (s_n == 3000) {      // every minute: how long it takes
#ifdef ELITE_MODEL_B
        say("PLAYER time avg %lu us max %lu us, cruise turbo %lu frames",
            (unsigned long)(s_us_sum / s_n), (unsigned long)s_us_max, (unsigned long)s_turbo_frames);
#else
        uint32_t lo = stack_low();
        if (s_frame_sp > lo && s_frame_sp - lo > s_stk_used) s_stk_used = s_frame_sp - lo;
        say("PLAYER time avg %lu us max %lu us, cruise turbo %lu frames, stack %lu bytes at most (of %lu; %lu free below)", (unsigned long) (s_us_sum / s_n), (unsigned long) s_us_max,
            (unsigned long) s_turbo_frames, (unsigned long) s_stk_used, (unsigned long) APP_STACK_SIZE, (unsigned long) (lo - STK_LO));
#endif
        s_turbo_frames = 0;
        s_us_max = s_us_sum = s_n = 0;
    }
}

static void hms(char *out, size_t n, uint32_t frames)
{
    uint32_t s = frames / 50;
    snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long) (s / 3600), (unsigned long) (s / 60 % 60), (unsigned long) (s % 60));
}

static bool elite_command(const char *cmd, char *reply, uint32_t reply_size)
{
    int w = !strncmp(cmd, "agent", 5) ? 5 : !strncmp(cmd, "player", 6) ? 6 : 0;
    if (!w || (cmd[w] && cmd[w] != ' ')) return false;
    const char *a = cmd[w] ? cmd + w + 1 : "";
    bool started = s_hook != NULL;
    if (!*a || !strcmp(a, "start") || !strcmp(a, "stop")) {
        if (!started) { snprintf(reply, reply_size, "AGENT not running here (see the boot message)"); return true; }
#ifdef ELITE_DUAL_BBC
        bool want = *a ? !strcmp(a, "start") : !(s_on || s_candidate);
        if (want && !s_on) {
            if (!ready_now(s_hook)) {
                clear_candidate();
                snprintf(reply, reply_size, "Start at the Elite title");
                return true;
            }
            start_commander();
        } else if (!want) {
            s_auto_stopped = true;
            clear_candidate();
            set_on(false);
        }
#else
        set_on(*a ? !strcmp(a, "start") : !s_on);
        s_boot_frames = ELITE_AUTOSTART;       // (asked for: no autostart after this)
#endif
        snprintf(reply, reply_size, "AGENT %s", s_on ? "on" : "off");
    } else if (!strncmp(a, "peek ", 5) && started) {    // the machine's RAM, as the player sees it: peek <hex> [n]
        unsigned long at = strtoul(a + 5, NULL, 16), n = 1;
        const char *sp = strchr(a + 5, ' ');
        if (sp) n = strtoul(sp + 1, NULL, 0);
        if (n > 32) n = 32;
        int k = snprintf(reply, reply_size, "AGENT %04lx:", at);
        for (unsigned long i = 0; i < n && at + i < s_hook->ram_size && k < (int) reply_size - 4; i++)
            k += snprintf(reply + k, reply_size - k, " %02x", s_hook->ram[at + i]);
    } else if (!strncmp(a, "load ", 5)) {         // a commander from the disc, when next docked (@ 1 name)
        strncpy(g_load_name, a + 5, 7);
        g_load_name[7] = 0;
        snprintf(reply, reply_size, "AGENT loading %s when docked", g_load_name);
    } else if (!strncmp(a, "mode ", 5)) {
        if (!strcmp(a + 5, "curious")) g_curious = 1;
        else if (!strcmp(a + 5, "efficient")) g_curious = 0;
        else { snprintf(reply, reply_size, "AGENT mode efficient|curious"); return true; }
        snprintf(reply, reply_size, "AGENT mode %s (from its next decision)", g_curious ? "curious" : "efficient");
    } else if (!strncmp(a, "fair", 4) && (!a[4] || a[4] == ' ')) {
#if NO_FAIR
        snprintf(reply, reply_size, "AGENT fair: not in this build (presto/app/build.sh --fair)");
        return true;
#else
        const char *v = a[4] ? a + 5 : "";
        if (!strcmp(v, "on")) g_fair = 3;
        else if (!strcmp(v, "off")) g_fair = 0;
        else if (!strcmp(v, "hands")) g_fair = 27;       // (and the hand limits: the stick's speed and noise, four keys)
        else if (!*v) g_fair = g_fair ? 0 : 3;
        else { snprintf(reply, reply_size, "AGENT fair on|off|hands"); return true; }
        snprintf(reply, reply_size, "AGENT fair %s (from the next frame)", g_fair == 27 ? "on, with the hand limits" : g_fair ? "on" : "off");
#endif
    } else if (!strncmp(a, "log ", 4)) {
        int l = atoi(a + 4);
        s_level = l < 0 ? 0 : l > PLOG_DEBUG ? PLOG_DEBUG : l;
        snprintf(reply, reply_size, "AGENT log level %d", s_level);
    } else if (!strncmp(a, "name ", 5)) {
        // (a commander's name in Elite: up to 7 letters and digits; it saves under this name)
        char n[8] = "";
        int k = 0;
        for (const char *q = a + 5; *q && k < 7; q++)
            if ((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9')) n[k++] = (char) (*q >= 'a' && *q <= 'z' ? *q - 32 : *q);
        if (!k) { snprintf(reply, reply_size, "AGENT name: 1 to 7 letters or digits"); return true; }
        memcpy(s_tot.name, n, sizeof n);
        { extern char g_name[8]; memcpy(g_name, n, sizeof n); }       // (saved as it from the next dock)
        save_totals();
        snprintf(reply, reply_size, "AGENT name %s", s_tot.name);
    } else if (!strcmp(a, "save")) {
        save_totals();
#ifdef ELITE_MODEL_B
        snprintf(reply, reply_size, "Totals are session only. The game saves at dock.");
#else
        snprintf(reply, reply_size, "AGENT totals saved");
#endif
#if !ELITE_HOOKS && AI_VIEWER
    } else if (!strcmp(a, "view")) {
        viewer_status(reply, (int) reply_size);
    } else if (!strncmp(a, "view ", 5)) {      // (the same swap as a tap on the panel)
        viewer_set(!strcmp(a + 5, "on"));
        viewer_status(reply, (int) reply_size);
#endif
    } else if (!strcmp(a, "net")) {     // the network flying now, for the web panel's diagram: read only, each sense an int16 of 1/256ths in hex (a reply's at most 256 bytes)
        extern float g_wsp_last_f[], g_dock_last_f[];
        extern uint32_t g_wsp_last_frame, g_dock_last_frame;
        extern int g_wsp_last_net;
        uint32_t f = s_io.frame;
        int fight = g_wsp_last_frame > 0 && f - g_wsp_last_frame < 30, dock = !fight && g_dock_last_frame > 0 && f - g_dock_last_frame < 30;
        const float *v = fight ? g_wsp_last_f : dock ? g_dock_last_f : NULL;
        int nv = fight ? WSP_NF : dock ? WSPD_N : 0;
        int o = snprintf(reply, reply_size, "{\"n\":%d,\"s\":\"", fight ? g_wsp_last_net : dock ? 3 : -1);
        for (int i = 0; i < nv && o + 7 < (int) reply_size; i++) {
            int q = (int) (v[i] * 256.0f + (v[i] < 0 ? -0.5f : 0.5f));
            q = q > 32767 ? 32767 : q < -32768 ? -32768 : q;
            o += snprintf(reply + o, reply_size - o, "%04x", (unsigned) (q & 0xFFFF));
        }
        snprintf(reply + o, reply_size - o, "\"}");
    } else if (!strncmp(a, "pilots ", 7)) {       // the modes' own AI pilots on or off (off: the C rules), to compare them on the board
        extern int g_pilots;
        g_pilots = !strcmp(a + 7, "on");
        snprintf(reply, reply_size, "AGENT pilots %s", g_pilots ? "on" : "off");
    } else if (!strcmp(a, "status")) {
        char t[16];
        hms(t, sizeof t, s_tot.car.frames);
        double ty = s_on && g_ev.id ? tally() : 0;
        snprintf(reply, reply_size, "AGENT %s %s %s%s, %s, tally %.1f of 6400, played %s, kills %lu, deaths %lu, pods %lu",
                 s_tot.name, s_on ? "on" : "off", g_curious ? "curious" : "efficient", g_fair ? " fair" : "", rank_of(ty), ty, t,
                 (unsigned long) s_tot.car.kills, (unsigned long) s_tot.car.deaths, (unsigned long) s_tot.car.pods);
    } else {
        snprintf(reply, reply_size, "AGENT commands: start, stop, mode efficient|curious, "
#if !NO_FAIR
                 "fair on|off|hands, "
#endif
                 "name <NAME>, log 0|1|2, status, save");
    }
    return true;
}

// the web page's panel: how it's doing, and its buttons
static void jstr(char *o, size_t n, const char *s)
{
    size_t k = 0;
    o[k++] = '"';
    for (; *s && k + 3 < n; s++) {
        if (*s == '"' || *s == '\\') o[k++] = '\\';
        o[k++] = (unsigned char) *s < 0x20 ? ' ' : *s;
    }
    o[k++] = '"';
    o[k] = 0;
}
static const char *elite_program_json(void)
{
    static char j[2200];
    if (!s_hook) return NULL;
    char t[16], where[48] = "-", doing[24] = "-", q[200];
    double ty = 0, cr = 0;
    int in_game = s_on && g_ev.id && !title() && (is_docked() || g_in_flight);
#ifdef ELITE_DUAL_BBC
    if (!s_on && s_candidate)
        snprintf(doing, sizeof doing, "Starting in %u s", (START_DELAY - s_wait + BBC_FPS - 1) / BBC_FPS);
    else if (!s_on)
        snprintf(doing, sizeof doing, "%s", s_auto_stopped ? "Stopped" : "Waiting for Elite");
#endif
    if (s_on && !in_game) snprintf(doing, sizeof doing, "starting the game");
    if (in_game) {
        ty = tally(), cr = cash() / 10.0;
        const sys_t *h = nearest_system(galaxy(), here_x(), here_y());
        snprintf(where, sizeof where, "%s, galaxy %d", witchspace() ? "witchspace" : h ? h->name : "?", galaxy() + 1);
        snprintf(doing, sizeof doing, "%s", is_docked() ? "docked" : g_phase == 1 ? "fighting" : witchspace() ? "in witchspace" : "flying");
    }
    char tl[16];
    hms(tl, sizeof tl, s_tot.life.frames);
    hms(t, sizeof t, s_tot.car.frames);
    int n = snprintf(j, sizeof j,
#ifdef ELITE_MODEL_B
        "{\"title\":\"Elite Agent - BBC Micro Model B - %s\",\"fields\":[[\"Commander\",\"%s\"],[\"Rank\",\"%s\"],[\"Tally\",\"%.1f\"],[\"Credits\",\"%.1f Cr\"],"
#else
        "{\"title\":\"Elite agent: %s\",\"fields\":[[\"Commander\",\"%s\"],[\"Rank\",\"%s\"],[\"Tally\",\"%.1f\"],[\"Credits\",\"%.1f Cr\"],"
#endif
        "[\"Where\",\"%s\"],[\"Doing\",\"%s\"],[\"Mode\",\"%s\"],[\"Career played\",\"%s\"],[\"Kills\",\"%lu\"],"
        "[\"Deaths\",\"%lu\"],[\"Escape pods\",\"%lu\"],[\"Fights\",\"%lu\"],[\"Docked\",\"%lu times\"],"
#ifdef ELITE_MODEL_B
        "[\"Careers since boot\",\"%lu, %s played\"],[\"All kills, deaths\",\"%lu, %lu\"],[\"Resets\",\"%lu\"],[\"Sideways RAM\",\"Standard Elite needs none. Solid Elite needs 4 x 16 KB.\"]],"
#else
        "[\"Careers since boot\",\"%lu, %s played\"],[\"All kills, deaths\",\"%lu, %lu\"],[\"Resets\",\"%lu\"]],"
#endif
        "\"progress\":{\"label\":\"To Elite: %.1f of 6400\",\"value\":%.1f,\"max\":6400},"
        "\"actions\":[{\"label\":\"%s\",\"cmd\":\"agent %s\",\"on\":%s},"
        "{\"label\":\"Efficient\",\"cmd\":\"agent mode efficient\",\"on\":%s},"
        "{\"label\":\"Curious\",\"cmd\":\"agent mode curious\",\"on\":%s}"
#if !NO_FAIR
        ",{\"label\":\"Fair\",\"cmd\":\"agent fair %s\",\"on\":%s}"
#endif
        "],\"log\":[",
        s_tot.name, in_game ? s_tot.cmdr : "-", rank_of(ty), ty, cr, where, doing, g_curious ? (g_fair ? "curious, fair" : "curious") : (g_fair ? "efficient, fair" : "efficient"), t,
        (unsigned long) s_tot.car.kills, (unsigned long) s_tot.car.deaths, (unsigned long) s_tot.car.pods,
        (unsigned long) s_tot.car.fights, (unsigned long) s_tot.car.docks,
        (unsigned long) s_tot.careers, tl, (unsigned long) s_tot.life.kills, (unsigned long) s_tot.life.deaths,
        (unsigned long) s_tot.resets, ty, ty,
#ifdef ELITE_DUAL_BBC
        (s_on || s_candidate) ? "Stop" : "Start", (s_on || s_candidate) ? "stop" : "start", s_on ? "true" : "false",
#else
        s_on ? "Stop" : "Start", s_on ? "stop" : "start", s_on ? "true" : "false",
#endif
        g_curious ? "false" : "true", g_curious ? "true" : "false"
#if !NO_FAIR
        , g_fair ? "off" : "on", g_fair ? "true" : "false"
#endif
        );
    for (int i = s_logn - 1, k = 0; i >= 0 && k < LOGN && n < (int) sizeof j - 220; i--, k++) {
        jstr(q, sizeof q, s_log[i % LOGN]);
        n += snprintf(j + n, sizeof j - n, "%s%s", k ? "," : "", q);
    }
    snprintf(j + n, sizeof j - n, "]}");
    return j;
}

#ifndef ELITE_MODEL_B
extern const struct machine_boot_image elite_splash;             // (the loading screen: presto/elite_splash.c)
static const struct machine_boot_image *elite_boot_image(void) { return &elite_splash; }

#endif
#if !ELITE_HOOKS
// The app's header (app_api.h): what it is, what it needs, where to call it
#ifndef ELITE_VERSION
#define ELITE_VERSION "dev"
#endif
#ifndef ELITE_DISC
#define ELITE_DISC ""               // (the disc it carries, its name: presto/app/build.sh)
#endif
#ifdef ELITE_MODEL_B
APP_HEADER(.machine = MACHINE_MODEL_BBC_B, .name = "elite-agent", .version = ELITE_VERSION, .disc = ELITE_DISC,
           .stack_size = 3072, .init = elite_init, .frame = elite_frame,
#else
APP_HEADER(.machine = MACHINE_MODEL_MASTER_128, .name = "elite-agent", .version = ELITE_VERSION, .disc = ELITE_DISC,
           .stack_size = 3072, .boot_image = elite_boot_image, .init = elite_init, .frame = elite_frame,
#endif
           .command = elite_command, .program_json = elite_program_json);
#else
// The first way: machine_hook.h's functions, called by the firmware it's built into
static void hook_log(const char *line) { printf("%s\n", line); }
static struct app_api s_hook_api = {.log = hook_log, .time_us = time_us_32, .turbo_get = machine_turbo_get, .turbo_set = machine_turbo_set};
static bool s_hook_tried;
void machine_frame_hook(const struct machine_hook_io *io)
{
    if (!s_hook_tried) {
        s_hook_tried = true;
        s_hook_api.io = io;
        elite_init(&s_hook_api);
    }
    if (s_hook) elite_frame(io);
}
bool machine_command_hook(const char *cmd, char *reply, uint32_t reply_size) { return elite_command(cmd, reply, reply_size); }
const char *machine_program_json(void) { return elite_program_json(); }
const struct machine_boot_image *machine_boot_image(void) { return elite_boot_image(); }
#endif
