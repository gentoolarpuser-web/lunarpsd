#include <stdint.h>
#include <stdbool.h>
#include "main.h"
#include "../boot/multiboot2.h"
#include "../drivers/serial.h"
#include "../drivers/framebuffer.h"
#include "../drivers/glyph.h"
#include "../cpu/gdt.h"
#include "../cpu/idt.h"
#include "../cpu/pic.h"
#include "../cpu/pit.h"
#include "../cpu/syscall.h"
#include "../drivers/keyboard.h"
#include "../mm/pmm.h"
#include "../mm/heap.h"
#include "../fs/ramfs.h"
#include "../fs/initrd.h"
#include "lpkg.h"
#include "shell.h"
#include "panic.h"
#include "string.h"

uint64_t vezer_mb2_info;
uint32_t vezer_mb2_magic;

static void dump_mb2_tags(uint64_t mb2_info)
{
    const struct mb2_info_header *info =
        (const struct mb2_info_header *)(uintptr_t)mb2_info;
    uint8_t *p = (uint8_t *)info + sizeof(*info);
    uint8_t *end = (uint8_t *)info + info->total_size;

    while (p + sizeof(struct mb2_tag) <= end) {
        const struct mb2_tag *tag = (const struct mb2_tag *)p;
        serial_printf("mb2 tag: type=%u size=%u\n", tag->type, tag->size);
        if (tag->type == MB2_TAG_FRAMEBUFFER) {
            const struct mb2_tag_framebuffer *f =
                (const struct mb2_tag_framebuffer *)p;
            serial_puts("  framebuffer addr=");
            serial_print_hex64(f->framebuffer_addr);
            serial_printf(" pitch=%u w=%u h=%u bpp=%u fbtype=%u\n",
                          f->framebuffer_pitch, f->framebuffer_width,
                          f->framebuffer_height, f->framebuffer_bpp,
                          f->framebuffer_type);

        }
        if (tag->type == MB2_TAG_END || tag->size == 0)
            break;
        p += (tag->size + 7u) & ~7u;
    }
}

static void halt_forever(void)
{
    for (;;)
        __asm__ volatile ("cli; hlt");
}

/* Enable SSE/SSE2 for Ring 3: clear CR0.EM, set CR0.MP, set
 * CR4.OSFXSR and CR4.OSXMMEXCPT. Real Linux binaries (musl,
 * glibc) use SSE2 for ordinary string and struct copies. */
static void sse_init(void)
{
    uint64_t cr0, cr4;
    __asm__ volatile ("movq %%cr0, %0" : "=r"(cr0));
    cr0 &= ~(1ull << 2); /* EM = 0 */
    cr0 |= (1ull << 1);  /* MP = 1 */
    __asm__ volatile ("movq %0, %%cr0" : : "r"(cr0));
    __asm__ volatile ("movq %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ull << 9) | (1ull << 10); /* OSFXSR | OSXMMEXCPT */
    __asm__ volatile ("movq %0, %%cr4" : : "r"(cr4));
}

static int bytes_all(const unsigned char *p, size_t n, unsigned char value)
{
    for (size_t i = 0; i < n; i++)
        if (p[i] != value)
            return 0;
    return 1;
}

#define HEAP_CHECK(cond, msg)                                                \
    do {                                                                     \
        if (!(cond)) {                                                       \
            serial_puts("heap selftest FAIL: " msg "\n");                    \
            return 0;                                                        \
        }                                                                    \
    } while (0)

/* Boot-time heap verification: alignment, zero-size, neighbouring
 * allocations must not overlap, split reuse after free, and full
 * coalescing (free bytes return to the initial value). */
static int heap_self_test(void)
{
    uint64_t free_at_start = heap_free_memory();

    unsigned char *a = kmalloc(64);
    unsigned char *b = kmalloc(100);
    void *z = kmalloc(0);
    HEAP_CHECK(a != NULL, "kmalloc(64) returned NULL");
    HEAP_CHECK(b != NULL, "kmalloc(100) returned NULL");
    HEAP_CHECK(z != NULL, "kmalloc(0) returned NULL");
    HEAP_CHECK(a != b && a != (unsigned char *)z && b != (unsigned char *)z,
               "allocations alias each other");
    HEAP_CHECK(((uintptr_t)a & 15u) == 0 && ((uintptr_t)b & 15u) == 0 &&
               ((uintptr_t)z & 15u) == 0, "allocation not 16-byte aligned");

    memset(a, 0x11, 64);
    memset(b, 0xA5, 100);

    unsigned char *c = kmalloc(4096);
    HEAP_CHECK(c != NULL, "kmalloc(4096) returned NULL");
    memset(c, 0x3C, 4096);
    HEAP_CHECK(bytes_all(a, 64, 0x11), "allocation a corrupted by c");
    HEAP_CHECK(bytes_all(b, 100, 0xA5), "allocation b corrupted by c");
    HEAP_CHECK(bytes_all(c, 4096, 0x3C), "allocation c pattern mismatch");

    kfree(b);
    unsigned char *d = kmalloc(32);
    HEAP_CHECK(d != NULL, "kmalloc(32) after kfree returned NULL");
    memset(d, 0x77, 32);
    HEAP_CHECK(bytes_all(a, 64, 0x11), "allocation a corrupted by reuse");
    HEAP_CHECK(bytes_all(c, 4096, 0x3C), "allocation c corrupted by reuse");

    kfree(z);
    kfree(a);
    kfree(c);
    kfree(d);

    unsigned char *big = kmalloc(8u * 1024u * 1024u);
    HEAP_CHECK(big != NULL, "8 MiB kmalloc after frees returned NULL");
    big[0] = 0x42;
    big[4u * 1024u * 1024u] = 0x43;
    big[8u * 1024u * 1024u - 1] = 0x44;
    HEAP_CHECK(big[0] == 0x42 && big[4u * 1024u * 1024u] == 0x43 &&
               big[8u * 1024u * 1024u - 1] == 0x44, "big allocation pattern mismatch");
    kfree(big);

    HEAP_CHECK(heap_free_memory() == free_at_start,
               "free bytes did not round-trip (coalescing broken)");
    return 1;
}

#undef HEAP_CHECK

/* Entry from boot.asm long-mode transition.
 * RDI = Multiboot2 Boot Information pointer, RSI = MB2 magic. */
void kmain(uint64_t mb2_info, uint64_t mb2_magic)
{
    vezer_mb2_info = mb2_info;
    vezer_mb2_magic = (uint32_t)mb2_magic;

    serial_init();
    serial_puts("LunarPSD 0.6.2 (Plain Standing Distro) booting on "
                "Vezer 0.6.2-vezer\n");
    serial_puts("mb2 magic = ");
    serial_print_hex64((uint32_t)mb2_magic);
    serial_puts("\nmb2 info  = ");
    serial_print_hex64(mb2_info);
    serial_putc('\n');

    if ((uint32_t)mb2_magic != MB2_MAGIC) {
        serial_puts("FATAL: bad Multiboot2 magic\n");
        halt_forever();
    }

    dump_mb2_tags(mb2_info);

    if (!framebuffer_init(mb2_info)) {
        serial_puts("FATAL: no usable RGB framebuffer from GRUB\n");
        halt_forever();
    }

    const struct framebuffer_info *fb = framebuffer_get();
    serial_printf("framebuffer: addr=%x pitch=%u width=%u height=%u bpp=%u\n",
                  (unsigned int)fb->addr, fb->pitch, fb->width,
                  fb->height, fb->bpp);

    fb_clear(FB_DEEP_SPACE);
    glyph_init();
    glyph_set_count(6);

    uint32_t tx = 16;
    uint32_t ty = 56;
    tx = fb_draw_string(tx, ty, "LUNARPSD", FB_REGOLITH, FB_DEEP_SPACE, 3);
    (void)tx;
    fb_draw_string(16, ty + 56, "0.6.2-vezer  x86_64", FB_REGOLITH, FB_DEEP_SPACE, 2);
    fb_draw_string(16, ty + 92, "plain standing distro  vezer kernel",
                   FB_CRATER, FB_DEEP_SPACE, 1);

    uint32_t ly = ty + 124;
    uint32_t lx = fb_draw_string(16, ly, "fb addr ", FB_EARTHSHINE, FB_DEEP_SPACE, 1);
    lx = fb_draw_uint_hex(lx, ly, fb->addr, FB_EARTHSHINE, FB_DEEP_SPACE, 1);
    lx = fb_draw_string(lx + 8, ly, "pitch ", FB_EARTHSHINE, FB_DEEP_SPACE, 1);
    fb_draw_uint_dec(lx, ly, fb->pitch, FB_EARTHSHINE, FB_DEEP_SPACE, 1);

    fb_draw_string(16, 204, "gdt/tss  idt  pic  pit 100hz",
                   FB_REGOLITH, FB_DEEP_SPACE, 1);
    fb_draw_string(16, 220, "pmm bitmap  heap kmalloc",
                   FB_REGOLITH, FB_DEEP_SPACE, 1);

    serial_puts("M1 OK: long mode reached, framebuffer banner drawn\n");

    /* M2+M3: descriptor tables, timer, keyboard. Interrupts stay
     * off (cli from boot) until every piece is installed. */
    gdt_init();
    idt_init();
    pic_init();
    pit_init(100);
    keyboard_init();
    sse_init();
    syscall_init();
    serial_puts("M2 OK: GDT/TSS loaded, IDT installed, PIC remapped to "
                "32/40, PIT 100 Hz\n");
    serial_puts("M3 OK: PS/2 keyboard on IRQ1, entering shell\n");

    /* M4: physical frames from the MB2 map, then the kernel heap. */
    pmm_init(mb2_info);
    heap_init();
    serial_printf("M4 PMM: usable %u MiB, free %u frames (%u MiB) "
                  "after reservations\n",
                  (unsigned int)((pmm_usable_frame_count() * 4096u) >> 20),
                  (unsigned int)pmm_free_frame_count(),
                  (unsigned int)((pmm_free_frame_count() * 4096u) >> 20));
    serial_printf("M4 heap: %u MiB total, %u bytes free\n",
                  (unsigned int)(heap_total_memory() >> 20),
                  (unsigned int)heap_free_memory());
    if (!heap_self_test())
        panic("kernel heap self-test failed");
    serial_puts("M4 OK: PMM bitmap + heap self-test passed\n");

    /* M5: in-memory filesystem, unpacked from the GRUB module. */
    ramfs_init();
    initrd_load(mb2_info);
    lpkg_init();
    serial_puts("M5 OK: ramfs + initrd ready\n");
    serial_printf("M11 OK: lpkg 0.6.2 ready (%u packages in REPO.DB)\n",
                  (unsigned int)lpkg_repo_count());
    serial_puts("M6 OK: history/cursor keys, edit editor, stat/heapinfo ready\n");
    serial_puts("M7 OK: LunarPSD theme + flaner ready\n");
    serial_puts("M9 OK: ring 3 + Linux x86_64 syscall layer ready\n");

    __asm__ volatile ("sti");
    shell_run();
}
