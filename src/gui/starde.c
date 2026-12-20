/* StarDE desktop environment: top global bar, floating dock, desktop icons,
 * live session switching with LunarDreamWM via Alt+W.
 *
 * Shares the same window pool as dream.c; session_mode selects rendering.
 * StarDE defines its own button layout so it does not depend on dream's
 * static ui_button / BTN_COUNT internals.
 */

#include "starde.h"
#include "dream.h"
#include "../drivers/keyboard.h"
#include "../fs/ramfs.h"
#include "../kernel/string.h"
#include "../kernel/shell.h"
#include "../cpu/pit.h"
#include "../gui/canvas.h"

/* App kind integers (match dream.c's enum app_kind values). */
#define APP_TERM 0
#define APP_FLANER 1
#define APP_NOTES 2
#define APP_LIFE 3
#define APP_FILES 4

/* ------------------------------------------------------------------- */
/* Static button data (owned by starde, not dream's static vars)        */

static struct starde_button top_btn   = { 6,      4,      80,     STARDE_TOP_BAR_H - 8 };
static struct starde_button dock_btns[STARDE_DOCK_COUNT];
static struct starde_button desk_icons[4];

static int starde_dock_x;
static int starde_dock_y;

static uint64_t starde_boot_ticks = 0;

/* ------------------------------------------------------------------- */
/* Initialise StarDE data (dock position, desktop icons, etc.)         */

void starde_init(void)
{
    /* Top-bar switch button (left side) */
    top_btn.x = 6;
    top_btn.y = 4;
    top_btn.w = TOP_BTN_W;
    top_btn.h = TOP_BTN_H;

    /* Star Dock – bottom centre, only shown in StarDE mode.
       Positioned so windows are clamped between y=34 and y=700. */
    starde_dock_x = (STARDE_SCREEN_W - STARDE_DOCK_COUNT * 64) / 2;
    starde_dock_y = DOCK_AREA_Y; /* = 708; dock is 48 tall, sits at y=708..756 */
    for (int i = 0; i < STARDE_DOCK_COUNT; i++) {
        dock_btns[i].x = starde_dock_x + i * 64;
        dock_btns[i].y = starde_dock_y;
        dock_btns[i].w = 64;
        dock_btns[i].h = STARDE_DOCK_H;
    }

    /* Four desktop shortcut icons (right side, below the switch),
       positioned above the dock so windows never overlap. */
    desk_icons[0].x = STARDE_SCREEN_W - 120; desk_icons[0].y = 34; /* Earth */
    desk_icons[0].w = 32; desk_icons[0].h = 32;
    desk_icons[1].x = STARDE_SCREEN_W - 80;  desk_icons[1].y = 34; /* Cyan */
    desk_icons[1].w = 32; desk_icons[1].h = 32;
    desk_icons[2].x = STARDE_SCREEN_W - 40;  desk_icons[2].y = 34; /* Amber */
    desk_icons[2].w = 32; desk_icons[2].h = 32;
    desk_icons[3].x = STARDE_SCREEN_W - 4;   desk_icons[3].y = 34; /* Term */
    desk_icons[3].w = 32; desk_icons[3].h = 32;

    starde_boot_ticks = pit_ticks();
}

/* ------------------------------------------------------------------- */
/* Render the StarDE top bar, dock and desktop icons                     */

void starde_render(void)
{
    /* --- Top bar (behind all windows) --------------------------------- */
    canvas_fill(&canvas, 0, 0, STARDE_SCREEN_W, STARDE_TOP_BAR_H, FB_STARDE_BG);

    /* Left badge – show current session name */
    const char *badge = session_mode ? "StarDE" : "LunarDreamWM";
    shell_print_at(8, 2, badge);

    /* Center switch button */
    canvas_fill(&canvas, top_btn.x, top_btn.y, top_btn.w, top_btn.h, FB_STARDE_BAR);
    canvas_rect(&canvas, top_btn.x, top_btn.y, top_btn.w, top_btn.h, FB_CYAN);
    shell_print_at(top_btn.x + 2, top_btn.y + 2,
                   "[Switch Mode (Alt+W)]");

    /* Right side: RAM | Uptime | [Exit] */
    char uptick_str[16];
    uint64_t upticks = pit_ticks() - starde_boot_ticks;
    int m = (int)(upticks / 1000);
    int s = m % 60; m /= 60;
    int h = m % 60; m /= 60;
    shell_snprintf(uptick_str, sizeof(uptick_str), "%02d:%02d:%02d", h, m, s);
    shell_print_at(STARDE_SCREEN_W - 140, 2, uptick_str);
    shell_print_at(STARDE_SCREEN_W - 70, 2, "[Exit]");

    /* --- Star Dock ------------------------------------------------------ */
    canvas_fill(&canvas, starde_dock_x, starde_dock_y, canvas.width, STARDE_DOCK_H, FB_STARDE_BG);
    for (int i = 0; i < STARDE_DOCK_COUNT; i++) {
        canvas_fill(&canvas, dock_btns[i].x, dock_btns[i].y, dock_btns[i].w,
                    dock_btns[i].h, FB_STARDE_BAR);
        const char *labels[] = { "Term", "Flaner", "Notes", "Files", "Life" };
        shell_print_at(dock_btns[i].x + 2, dock_btns[i].y + 2, labels[i]);
    }

    /* --- Desktop icons -------------------------------------------------- */
    static const char *desktop_labels[] = { "Earth", "Cyan", "Amber", "Term" };
    static const uint32_t desktop_colors[] = { FB_CYAN, FB_CYAN, FB_AMBER, FB_CYAN };
    for (int i = 0; i < 4; i++) {
        canvas_fill(&canvas, desk_icons[i].x, desk_icons[i].y, desk_icons[i].w,
                    desk_icons[i].h, FB_STARDE_BG);
        canvas_fill(&canvas, desk_icons[i].x + 2, desk_icons[i].y + 2,
                    desk_icons[i].w - 4, desk_icons[i].h - 4, desktop_colors[i]);
        shell_print_at(desk_icons[i].x + 2, desk_icons[i].y + 2,
                       desktop_labels[i]);
    }
}

/* ------------------------------------------------------------------- */
/* Mouse handling for StarDE (dock, icons, window drag)                */

void starde_handle_mouse(int mx, int my, int b)
{
    (void)b;

/* Top-bar switch */
    if (mx >= top_btn.x && mx < top_btn.x + top_btn.w &&
        my >= top_btn.y && my < top_btn.y + top_btn.h) {
        /* Clicking switches session; handled in dream's alt_action */
        return;
    }

    /* Dock icons – only active in StarDE mode */
    for (int i = 0; i < STARDE_DOCK_COUNT; i++) {
        if (mx >= dock_btns[i].x && mx < dock_btns[i].x + dock_btns[i].w &&
            my >= dock_btns[i].y && my < dock_btns[i].y + dock_btns[i].h) {
            switch (i) {
                case 0:  spawn_window(APP_TERM); break;
                case 1:  spawn_window(APP_FLANER); break;
                case 2:  spawn_window(APP_NOTES); break;
                case 3:  spawn_window(APP_FILES); break;
                case 4:  spawn_window(APP_LIFE);  break;
            }
            return;
        }
    }

    /* Desktop icons – only active in StarDE mode, above the dock */
    for (int i = 0; i < 4; i++) {
        if (mx >= desk_icons[i].x && mx < desk_icons[i].x + desk_icons[i].w &&
            my >= desk_icons[i].y && my < desk_icons[i].y + desk_icons[i].h) {
            if (i == 3) spawn_window(APP_TERM); /* Term icon */
            return;
        }
    }

    /* Fallback: normal dream window drag (via dream's handle_mouse) */
    handle_mouse();
}

/* ------------------------------------------------------------------- */
/* Session toggle (Alt+W) – shared across the whole system             */

void starde_toggle_session(void)
{
    static int starde_enabled = 0;
    starde_enabled = !starde_enabled;
    if (starde_enabled) {
        session_mode = 1; /* StarDE */
        starde_init();
        starde_render();
        shell_println("StarDE enabled");
    } else {
        session_mode = 0; /* LunarDreamWM */
        shell_println("LunarDreamWM enabled");
    }
}