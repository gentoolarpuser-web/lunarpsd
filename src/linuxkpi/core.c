/* LinuxKPI core: PCI core + driver registration, MMIO remap, delays,
 * firmware loader, sk_buff allocator and the workqueue. */
#include <linux/types.h>
#include <linux/pci.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/skbuff.h>
#include <linux/workqueue.h>
#include <linux/slab.h>
#include <linux/errno.h>
#include <linux/printk.h>
#include <linux/irqflags.h>
#include "../cpu/io.h"
#include "../cpu/pit.h"
#include "../cpu/idt.h"
#include "../kernel/string.h"
#include "../fs/ramfs.h"

/* --- MMIO ----------------------------------------------------------- */

void *ioremap(unsigned long phys_addr, unsigned long size)
{
    (void)size;
    if (phys_addr >= 0x100000000ull)
        return 0; /* outside the 4 GiB identity map */
    return (void *)(uintptr_t)phys_addr;
}

void iounmap(const volatile void *addr)
{
    (void)addr;
}

/* --- delays --------------------------------------------------------- */

void udelay(unsigned long usecs)
{
    /* Busy loop; the kernel has no fine-grained clock exposed. */
    for (volatile unsigned long i = 0; i < usecs * 50ul; i++)
        ;
}

void mdelay(unsigned long msecs)
{
    for (unsigned long i = 0; i < msecs; i++)
        udelay(1000);
}

void msleep(unsigned int msecs)
{
    if (msecs == 0)
        return;
    unsigned long flags = lk_irq_save();
    local_irq_enable();
    uint64_t until = pit_ticks() + (msecs + 9) / 10;
    while (pit_ticks() < until)
        __asm__ volatile ("hlt");
    lk_irq_restore(flags);
}

void ssleep(unsigned int seconds)
{
    msleep(seconds * 1000);
}

/* --- printk --------------------------------------------------------- */

/* pr_* map straight onto serial_printf in linux/printk.h. */

/* --- PCI core ------------------------------------------------------- */

#define PCI_CONFIG_ADDRESS 0xCF8
#define PCI_CONFIG_DATA 0xCFC
#define MAX_PCI_DEVICES 32

static struct pci_dev pci_devices[MAX_PCI_DEVICES];
static int pci_device_count;
static struct pci_driver *pci_driver_list[8];
static int pci_driver_count;
static int pci_scanned;

static u32 pci_config_read(u8 bus, u8 slot, u8 func, u8 off)
{
    u32 address = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) |
                  ((u32)func << 8) | (off & 0xFC);
    outl(PCI_CONFIG_ADDRESS, address);
    return inl(PCI_CONFIG_DATA);
}

static void pci_config_write(u8 bus, u8 slot, u8 func, u8 off, u32 value)
{
    u32 address = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) |
                  ((u32)func << 8) | (off & 0xFC);
    outl(PCI_CONFIG_ADDRESS, address);
    outl(PCI_CONFIG_DATA, value);
}

u32 pci_read_config_dword(struct pci_dev *dev, int where)
{
    return pci_config_read(dev->bus, dev->slot, dev->func, (u8)where);
}

u16 pci_read_config_word(struct pci_dev *dev, int where)
{
    u32 value = pci_config_read(dev->bus, dev->slot, dev->func, (u8)where);
    return (u16)(value >> ((where & 2) * 8));
}

u8 pci_read_config_byte(struct pci_dev *dev, int where)
{
    u32 value = pci_config_read(dev->bus, dev->slot, dev->func, (u8)where);
    return (u8)(value >> ((where & 3) * 8));
}

void pci_write_config_dword(struct pci_dev *dev, int where, u32 value)
{
    pci_config_write(dev->bus, dev->slot, dev->func, (u8)where, value);
}

void pci_write_config_word(struct pci_dev *dev, int where, u16 value)
{
    u32 old = pci_config_read(dev->bus, dev->slot, dev->func, (u8)where);
    int shift = (where & 2) * 8;
    old = (old & ~(0xFFFFu << shift)) | ((u32)value << shift);
    pci_config_write(dev->bus, dev->slot, dev->func, (u8)where, old);
}

void pci_write_config_byte(struct pci_dev *dev, int where, u8 value)
{
    u32 old = pci_config_read(dev->bus, dev->slot, dev->func, (u8)where);
    int shift = (where & 3) * 8;
    old = (old & ~(0xFFu << shift)) | ((u32)value << shift);
    pci_config_write(dev->bus, dev->slot, dev->func, (u8)where, old);
}

static void pci_scan_bus(void)
{
    if (pci_scanned)
        return;
    pci_scanned = 1;
    pci_device_count = 0;
    for (int slot = 0; slot < 32; slot++) {
        for (int func = 0; func < 8; func++) {
            u32 id = pci_config_read(0, (u8)slot, (u8)func, 0);
            u16 vendor = (u16)(id & 0xFFFF);
            if (vendor == 0xFFFF)
                continue;
            if (pci_device_count >= MAX_PCI_DEVICES)
                return;
            struct pci_dev *dev = &pci_devices[pci_device_count++];
            memset(dev, 0, sizeof(*dev));
            dev->bus = 0;
            dev->slot = (u8)slot;
            dev->func = (u8)func;
            dev->vendor = vendor;
            dev->device = (u16)(id >> 16);
            dev->revision = (u8)pci_config_read(0, (u8)slot, (u8)func, 0x08);
            dev->class_ = pci_config_read(0, (u8)slot, (u8)func, 0x08) >> 8;
            dev->subsystem_vendor = (u16)pci_config_read(0, (u8)slot, (u8)func, 0x2C);
            dev->subsystem_device = (u16)(pci_config_read(0, (u8)slot, (u8)func, 0x2C) >> 16);
            dev->command = (u16)pci_config_read(0, (u8)slot, (u8)func, PCI_COMMAND);
            dev->irq = (u8)pci_config_read(0, (u8)slot, (u8)func, PCI_INTERRUPT_LINE);
            for (int bar = 0; bar < 6; bar++)
                dev->resource[bar] = pci_config_read(0, (u8)slot, (u8)func,
                                                    PCI_BASE_ADDRESS_0 + bar * 4);
            if (func == 0) {
                u32 header = pci_config_read(0, (u8)slot, 0, 0x0C);
                if (!((header >> 16) & 0x80))
                    break; /* single-function device */
            }
        }
    }
}

static int pci_id_match(const struct pci_device_id *id, const struct pci_dev *dev)
{
    if (!id)
        return 0;
    if (id->vendor != PCI_ANY_ID && id->vendor != dev->vendor)
        return 0;
    if (id->device != PCI_ANY_ID && id->device != dev->device)
        return 0;
    if (id->subvendor != PCI_ANY_ID && id->subvendor != dev->subsystem_vendor)
        return 0;
    if (id->subdevice != PCI_ANY_ID && id->subdevice != dev->subsystem_device)
        return 0;
    if (id->class_mask &&
        ((dev->class_ ^ id->class_) & id->class_mask) != 0)
        return 0;
    return 1;
}

int pci_register_driver(struct pci_driver *driver)
{
    pci_scan_bus();
    if (pci_driver_count < 8)
        pci_driver_list[pci_driver_count++] = driver;

    int probed = 0;
    for (int d = 0; d < pci_device_count; d++) {
        struct pci_dev *dev = &pci_devices[d];
        if (dev->driver)
            continue;
        for (const struct pci_device_id *id = driver->id_table; id && id->vendor; id++) {
            if (!pci_id_match(id, dev))
                continue;
            dev->driver = driver;
            dev->dev.name = driver->name;
            if (driver->probe) {
                int rc = driver->probe(dev, id);
                if (rc != 0)
                    pr_info("pci: %s probe failed (%d)\n", driver->name, rc);
            }
            probed++;
            break;
        }
    }
    (void)probed;
    return 0;
}

void pci_unregister_driver(struct pci_driver *driver)
{
    for (int d = 0; d < pci_device_count; d++) {
        if (pci_devices[d].driver == driver) {
            if (driver->remove)
                driver->remove(&pci_devices[d]);
            pci_devices[d].driver = 0;
        }
    }
    for (int i = 0; i < pci_driver_count; i++) {
        if (pci_driver_list[i] == driver) {
            pci_driver_list[i] = pci_driver_list[pci_driver_count - 1];
            pci_driver_count--;
            break;
        }
    }
}

int pci_enable_device(struct pci_dev *dev)
{
    u16 command = pci_read_config_word(dev, PCI_COMMAND);
    command |= PCI_COMMAND_IO | PCI_COMMAND_MEMORY;
    pci_write_config_word(dev, PCI_COMMAND, command);
    dev->command = command;
    return 0;
}

void pci_disable_device(struct pci_dev *dev)
{
    u16 command = pci_read_config_word(dev, PCI_COMMAND);
    command &= (u16)~(PCI_COMMAND_IO | PCI_COMMAND_MEMORY);
    pci_write_config_word(dev, PCI_COMMAND, command);
    dev->command = command;
}

void pci_set_master(struct pci_dev *dev)
{
    u16 command = pci_read_config_word(dev, PCI_COMMAND);
    command |= PCI_COMMAND_MASTER;
    pci_write_config_word(dev, PCI_COMMAND, command);
    dev->command = command;
}

int pci_request_regions(struct pci_dev *dev, const char *name)
{
    (void)dev;
    (void)name;
    return 0;
}

void pci_release_regions(struct pci_dev *dev)
{
    (void)dev;
}

void *pci_iomap(struct pci_dev *dev, int bar, unsigned long maxlen)
{
    (void)maxlen;
    if (bar < 0 || bar > 5)
        return 0;
    return ioremap(dev->resource[bar] & ~0xFull, 0x1000);
}

void pci_iounmap(struct pci_dev *dev, void *addr)
{
    (void)dev;
    iounmap(addr);
}

int pci_alloc_irq_vectors(struct pci_dev *dev, unsigned int min_vecs,
                         unsigned int max_vecs, unsigned long flags)
{
    (void)max_vecs;
    (void)flags;
    if (dev->irq == 0 || dev->irq == 0xFF)
        return (int)min_vecs == 0 ? 0 : -ENODEV;
    return 1;
}

void pci_free_irq_vectors(struct pci_dev *dev)
{
    (void)dev;
}

/* --- IRQ registration ----------------------------------------------- */

static struct {
    irq_handler_t handler;
    void *dev_id;
} lk_irq_slots[16];

static void lk_irq_trampoline(struct interrupt_frame *frame)
{
    uint8_t line = (uint8_t)(frame->vector - 32);
    if (line < 16 && lk_irq_slots[line].handler)
        lk_irq_slots[line].handler(line, lk_irq_slots[line].dev_id);
}

int request_irq(unsigned int irq, irq_handler_t handler,
                unsigned long flags, const char *name, void *dev)
{
    (void)flags;
    (void)name;
    if (irq >= 16 || !handler)
        return -EINVAL;
    lk_irq_slots[irq].handler = handler;
    lk_irq_slots[irq].dev_id = dev;
    irq_register_handler((uint8_t)irq, lk_irq_trampoline);
    return 0;
}

void free_irq(unsigned int irq, void *dev)
{
    (void)dev;
    if (irq < 16) {
        lk_irq_slots[irq].handler = 0;
        lk_irq_slots[irq].dev_id = 0;
        irq_register_handler((uint8_t)irq, 0);
    }
}

/* --- firmware loader ------------------------------------------------ */

int request_firmware(const struct firmware **fw, const char *name,
                     struct device *dev)
{
    (void)dev;
    char path[192];
    size_t pos = 0;
    const char *prefix = "/lib/firmware/";
    while (*prefix && pos + 1 < sizeof(path))
        path[pos++] = *prefix++;
    for (const char *s = name; *s && pos + 1 < sizeof(path); s++)
        path[pos++] = *s;
    path[pos] = '\0';

    struct ramfs_node *node = ramfs_resolve(ramfs_root(), path);
    if (!node || !ramfs_is_file(node))
        return -ENOENT;

    struct firmware *out = lk_kmalloc(sizeof(*out));
    if (!out)
        return -ENOMEM;
    u8 *data = lk_kmalloc(node->size ? (size_t)node->size : 1);
    if (!data) {
        lk_kfree(out);
        return -ENOMEM;
    }
    memcpy(data, node->data, (size_t)node->size);
    out->size = (size_t)node->size;
    out->data = data;
    *fw = out;
    return 0;
}

void release_firmware(const struct firmware *fw)
{
    if (!fw)
        return;
    lk_kfree((void *)fw->data);
    lk_kfree((void *)fw);
}

/* --- sk_buff -------------------------------------------------------- */

struct sk_buff *alloc_skb(unsigned int size, gfp_t priority)
{
    (void)priority;
    struct sk_buff *skb = lk_kmalloc(sizeof(*skb));
    if (!skb)
        return 0;
    u8 *data = lk_kmalloc(size ? size : 1);
    if (!data) {
        lk_kfree(skb);
        return 0;
    }
    memset(skb, 0, sizeof(*skb));
    skb->head = data;
    skb->data = data;
    skb->tail = data;
    skb->end = data + size;
    return skb;
}

void kfree_skb(struct sk_buff *skb)
{
    if (!skb)
        return;
    lk_kfree(skb->head);
    lk_kfree(skb);
}

void skb_queue_tail(struct sk_buff **queue, struct sk_buff *skb)
{
    skb->next = 0;
    skb->prev = 0;
    if (!*queue) {
        *queue = skb;
        return;
    }
    struct sk_buff *tail = *queue;
    while (tail->next)
        tail = tail->next;
    tail->next = skb;
    skb->prev = tail;
}

struct sk_buff *skb_dequeue(struct sk_buff **queue)
{
    struct sk_buff *head = *queue;
    if (!head)
        return 0;
    *queue = head->next;
    if (*queue)
        (*queue)->prev = 0;
    head->next = 0;
    return head;
}

/* --- workqueue ------------------------------------------------------ */

static struct work_struct *work_head;
static struct work_struct *work_tail;

bool schedule_work(struct work_struct *work)
{
    unsigned long flags = lk_irq_save();
    if (work->pending) {
        lk_irq_restore(flags);
        return false;
    }
    work->pending = 1;
    work->next = 0;
    if (work_tail)
        work_tail->next = work;
    else
        work_head = work;
    work_tail = work;
    lk_irq_restore(flags);
    return true;
}

void lk_run_workqueue(void)
{
    for (;;) {
        unsigned long flags = lk_irq_save();
        struct work_struct *work = work_head;
        if (work) {
            work_head = work->next;
            if (!work_head)
                work_tail = 0;
            work->next = 0;
            work->pending = 0;
        }
        lk_irq_restore(flags);
        if (!work)
            break;
        work->func(work);
    }
}

struct workqueue_struct *create_workqueue(const char *name)
{
    (void)name;
    static struct workqueue_struct wq;
    return &wq;
}

void destroy_workqueue(struct workqueue_struct *wq)
{
    (void)wq;
}

void flush_workqueue(struct workqueue_struct *wq)
{
    (void)wq;
    lk_run_workqueue();
}

/* --- kmem_cache ----------------------------------------------------- */

struct kmem_cache *kmem_cache_create(const char *name, size_t size,
                                     size_t align, unsigned long flags,
                                     void (*ctor)(void *))
{
    (void)name;
    (void)align;
    (void)flags;
    (void)ctor;
    struct kmem_cache *cache = lk_kmalloc(sizeof(*cache));
    if (cache)
        cache->size = size;
    return cache;
}

void *kmem_cache_alloc(struct kmem_cache *cache, gfp_t flags)
{
    (void)flags;
    return lk_kmalloc(cache->size);
}

void kmem_cache_free(struct kmem_cache *cache, void *obj)
{
    (void)cache;
    lk_kfree(obj);
}

void kmem_cache_destroy(struct kmem_cache *cache)
{
    lk_kfree(cache);
}
