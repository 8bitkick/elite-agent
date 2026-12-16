// Shared by the two slot images. Each hook represents one emulated BBC frame.
enum { BBC_FPS = 50, START_DELAY = 5 * BBC_FPS };
static const char *s_candidate;  // stable, distinct edition names (both Model B variants use EV_DISC)
static unsigned s_wait;
static bool s_auto_stopped;

static void clear_candidate(void)
{
    s_candidate = NULL;
    s_wait = 0;
}

static bool ready_now(const struct machine_hook_io *io)
{
    // The pilot caches its memory map during play. Never trust it while arming.
    elite_forget();
    return game_ready(io);
}

static void start_commander(void)
{
    clear_candidate();
    s_auto_stopped = false;
    set_on(true);
    memcpy(g_load_name, s_tot.name, sizeof g_load_name - 1);
    g_load_name[sizeof g_load_name - 1] = 0;
}

static void try_auto_start(const struct machine_hook_io *io)
{
    if (s_on || s_auto_stopped) return;
    // Poll twice a second until ready, then verify every frame for five seconds.
    if (!s_candidate && io->frame % (BBC_FPS / 2)) return;
    if (!ready_now(io)) {
        clear_candidate();
    } else if (s_candidate != g_ev.name) {
        s_candidate = g_ev.name;
        s_wait = 0;
    } else if (++s_wait == START_DELAY) {
        start_commander();
    }
}
