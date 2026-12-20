#pragma once

/* LunarDream: native mouse + keyboard window manager for LunarPSD.
 * Runs in kernel context from the `dream`/`gui` shell command and
 * returns to the text console when exited (Alt+Shift+E or [Exit]). */
void dream_run(void);
