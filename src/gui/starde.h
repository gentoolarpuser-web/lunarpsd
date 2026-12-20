#ifndef STARDE_H
#define STARDE_H

#include <stdint.h>

#define STARDE_TOP_BAR_H 28
#define STARDE_DOCK_H  48
#define STARDE_DOCK_COUNT 5

/* Display dimensions (1024x768 VESA mode) */
#define STARDE_SCREEN_W  1024
#define STARDE_SCREEN_H  768

/* Colours (ARGB) */
#define FB_STARDE_BG      0xFF0F141Du
#define FB_STARDE_BAR     0xFF1E2131u
#define FB_STARDE_ACCENT  0xFF38BDF8u
#define FB_AMBER          0xFFFFF59Eu
#define FB_CYAN           0xFF38BDF8u
#define FB_DEEP_VOID      0xFF07090Du

/* Button rectangle (self-contained; dream.c also has ui_button but we
   keep our own so starde_init/starde_render don't need dream's static types). */
struct starde_button {
    int x, y, w, h;
};

#define BTN_SWITCH_WM 0
#define BTN_DOCK_TERM   1
#define BTN_DOCK_FLANER 2
#define BTN_DOCK_NOTES  3
#define BTN_DOCK_FILES  4
#define BTN_DOCK_LIFE   5

/* Desktop icon indices */
#define BTN_DESK_EARTH  6
#define BTN_DESK_CYAN   7
#define BTN_DESK_AMBER  8
#define BTN_DESK_TERM9  9

/* Session mode */
enum { SESSION_WM = 0, SESSION_STARDE = 1 };

/* Top-bar layout constants */
#define TOP_BAR_BADGE_W  72
#define TOP_BTN_W        88
#define TOP_BTN_H        (STARDE_TOP_BAR_H - 4)
#define RIGHT_INDENT     12

/* Dock layout constants – centred at the bottom, clamped so windows
   never cover the top bar (y < 34) or the dock (y >= 708). */
#define DOCK_AREA_Y      708
#define DOCK_AREA_H      48
#define WINDOW_MAX_Y     700
#define WINDOW_MIN_Y      34
#define WINDOW_MAX_Y     700
#define WINDOW_MIN_Y      34

/* StarDE initialisation / rendering */
void starde_init(void);
void starde_render(void);
void starde_handle_mouse(int mx, int my, int b);
void starde_toggle_session(void);

#endif /* STARDE_H */