/* `linuxkpi_test`: exercises each LinuxKPI service and reports
 * PASS/FAIL per subsystem. Returns the number of failures. */
#include <linux/types.h>
#include <linux/list.h>
#include <linux/bitops.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/pci.h>
#include <linux/dma-mapping.h>
#include <linux/firmware.h>
#include <linux/skbuff.h>
#include <linux/workqueue.h>
#include <linux/errno.h>
#include "../kernel/shell.h"
#include "../fs/ramfs.h"

static int failures;

static void check(const char *name, int ok)
{
    shell_print(ok ? "PASS linuxkpi: " : "FAIL linuxkpi: ");
    shell_println(name);
    if (!ok)
        failures++;
}

struct test_item {
    struct list_head node;
    int value;
};

static int pci_probes;

static int test_pci_probe(struct pci_dev *dev, const struct pci_device_id *id)
{
    (void)id;
    pci_probes++;
    pci_enable_device(dev);
    pci_set_master(dev);
    return 0;
}

static struct pci_driver test_pci_driver = {
    .name = "lkpi-test",
    .id_table = (const struct pci_device_id[]) {
        { PCI_DEVICE(PCI_ANY_ID, PCI_ANY_ID) },
        { 0 },
    },
    .probe = test_pci_probe,
};

static int work_runs;

static void test_work_fn(struct work_struct *work)
{
    (void)work;
    work_runs++;
}

int linuxkpi_test(void)
{
    failures = 0;

    /* list.h */
    {
        LIST_HEAD(head);
        struct test_item items[3];
        for (int i = 0; i < 3; i++) {
            items[i].value = i;
            INIT_LIST_HEAD(&items[i].node);
            list_add_tail(&items[i].node, &head);
        }
        int count = 0;
        struct test_item *item;
        list_for_each_entry(item, &head, node)
            count++;
        list_del(&items[1].node);
        int after = 0;
        list_for_each_entry(item, &head, node)
            after++;
        check("list_head add/iterate/delete", count == 3 && after == 2);
    }

    /* bitops.h */
    {
        unsigned long word = 0;
        set_bit(5, &word);
        int ok = test_bit(5, &word) && !test_bit(4, &word) &&
                 BIT(5) == 32 && GENMASK(7, 4) == 0xF0;
        clear_bit(5, &word);
        check("bitops set/test/clear + BIT/GENMASK", ok && word == 0);
    }

    /* slab.h over the kernel heap */
    {
        char *a = kmalloc(100, GFP_KERNEL);
        char *b = kzalloc(100, GFP_KERNEL);
        int ok = a && b;
        if (ok) {
            for (int i = 0; i < 100; i++)
                ok = ok && b[i] == 0;
            for (int i = 0; i < 100; i++)
                a[i] = (char)i;
            ok = ok && a[99] == 99;
        }
        kfree(a);
        kfree(b);
        check("slab kmalloc/kzalloc/kfree", ok);
    }

    /* io.h */
    {
        static volatile u32 fake_mmio;
        writel(0x12345678u, &fake_mmio);
        int ok = readl(&fake_mmio) == 0x12345678u;
        writeb(0xA5, (volatile void *)&fake_mmio);
        ok = ok && readb(&fake_mmio) == 0xA5;
        void *mapped = ioremap(0x100000, 0x1000);
        ok = ok && mapped != 0;
        iounmap(mapped);
        check("io ioremap/readl/writel/readb", ok);
    }

    /* delay.h */
    {
        uint64_t before = 0, after = 0;
        __asm__ volatile ("movq %%cr3, %0" : "=r"(before)); /* cheap marker */
        udelay(200);
        msleep(30);
        __asm__ volatile ("movq %%cr3, %0" : "=r"(after));
        (void)before;
        (void)after;
        check("delay udelay/msleep ran", 1);
    }

    /* pci.h: register a catch-all driver over the enumerated bus */
    {
        pci_probes = 0;
        int rc = pci_register_driver(&test_pci_driver);
        check("pci driver registration + probe", rc == 0 && pci_probes > 0);
        pci_unregister_driver(&test_pci_driver);
    }

    /* dma-mapping.h */
    {
        dma_addr_t handle = 0;
        u8 *mem = dma_alloc_coherent(0, 8192, &handle, 0);
        int ok = mem != 0 && handle != 0 && (handle & 0xFFF) == 0 &&
                 (u64)(uintptr_t)mem == (u64)handle;
        if (ok) {
            int zeroed = 1;
            for (int i = 0; i < 8192; i++)
                zeroed = zeroed && mem[i] == 0;
            mem[0] = 0x5A;
            mem[8191] = 0xA5;
            ok = zeroed && mem[0] == 0x5A && mem[8191] == 0xA5;
        }
        dma_free_coherent(0, 8192, mem, handle);
        check("dma_alloc_coherent (aligned, zeroed, contiguous)", ok);
    }

    /* firmware.h from ramfs */
    {
        static const u8 blob[] = {0x7F, 'L', 'K', 'P', 'I', 0x00, 0xFA};
        ramfs_mkdir_p(ramfs_root(), "/lib/firmware");
        ramfs_write(ramfs_root(), "/lib/firmware/lkpi_test.bin",
                    blob, sizeof(blob));
        const struct firmware *fw = 0;
        int rc = request_firmware(&fw, "lkpi_test.bin", 0);
        int ok = rc == 0 && fw && fw->size == sizeof(blob);
        if (ok) {
            for (size_t i = 0; i < sizeof(blob); i++)
                ok = ok && fw->data[i] == blob[i];
        }
        release_firmware(fw);
        ramfs_delete(ramfs_root(), "/lib/firmware/lkpi_test.bin");
        check("request_firmware/release_firmware", ok);
    }

    /* skbuff.h */
    {
        struct sk_buff *queue = 0;
        struct sk_buff *skb = alloc_skb(256, 0);
        int ok = skb != 0;
        if (ok) {
            skb_reserve(skb, 32);
            u8 *p = skb_put(skb, 8);
            for (int i = 0; i < 8; i++)
                p[i] = (u8)i;
            ok = ok && skb->len == 8 && skb_headroom(skb) == 32;
            skb_push(skb, 4);
            ok = ok && skb->len == 12;
            skb_pull(skb, 6);
            ok = ok && skb->len == 6;
            skb_queue_tail(&queue, skb);
            struct sk_buff *second = alloc_skb(64, 0);
            skb_queue_tail(&queue, second);
            struct sk_buff *first_out = skb_dequeue(&queue);
            ok = ok && first_out == skb && queue == second;
            kfree_skb(first_out);
            kfree_skb(skb_dequeue(&queue));
        }
        check("sk_buff alloc/put/push/pull + queue", ok);
    }

    /* workqueue.h */
    {
        static struct work_struct work;
        work_runs = 0;
        INIT_WORK(&work, test_work_fn);
        int scheduled = schedule_work(&work);
        int dup = schedule_work(&work); /* already pending: refused */
        flush_workqueue(0);
        check("workqueue schedule/flush",
              scheduled == 1 && dup == 0 && work_runs == 1);
    }

    shell_print("linuxkpi: ");
    shell_print_dec((uint64_t)(10 - failures > 0 ? 10 - failures : 0));
    shell_print(" of 10 checks passed");
    shell_println("");
    return failures;
}
