#pragma once
#include <stdint.h>

struct mouse_state {
    int x;
    int y;
    int left;
    int right;
};

/* Initialise the PS/2 auxiliary device, enable IRQ 12 and centre
 * the pointer. Call after pic_init()/idt_init(). */
void mouse_init(void);

/* Snapshot of the pointer (IRQ-updated, so this is cheap and safe). */
void mouse_get_state(struct mouse_state *out);

/* Feed one auxiliary byte (called by the shared 8042 dispatcher). */
void mouse_handle_byte(uint8_t data);

/* IRQ 12 only updates the pointer state and sets this flag; the WM
 * loop decides when to re-blit. Returns 1 (and clears) if the
 * pointer moved or a button changed since the last call. */
int mouse_consume_dirty(void);

/* Pointer speed multiplier (1 = raw). LunarDream sets 3. */
void mouse_set_sensitivity(int factor);

/* Poll the QEMU/VMware absolute pointer when available; the WM loop
 * calls this, never the IRQ handler. mouse_vmmouse_active() reports
 * whether the probe succeeded. */
void mouse_poll(void);
int mouse_vmmouse_active(void);
