#pragma once
#include <linux/types.h>
#include <linux/list.h>
#include <linux/device.h>

#define PCI_ANY_ID (~0u)

struct pci_device_id {
    u32 vendor, device;
    u32 subvendor, subdevice;
    u32 class_, class_mask;
    unsigned long driver_data;
};

#define PCI_DEVICE(vend, dev) \
    .vendor = (vend), .device = (dev), \
    .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID
#define PCI_DEVICE_CLASS(cls, mask) \
    .class_ = (cls), .class_mask = (mask), \
    .vendor = PCI_ANY_ID, .device = PCI_ANY_ID
#define PCI_DEVICE_DATA(vend, dev, data) \
    .vendor = (vend), .device = (dev), \
    .subvendor = PCI_ANY_ID, .subdevice = PCI_ANY_ID, \
    .driver_data = (unsigned long)(data)

struct pci_dev {
    struct list_head bus_list;
    struct device dev;
    u16 vendor, device;
    u16 subsystem_vendor, subsystem_device;
    u16 command;
    u8 bus, slot, func, irq, revision;
    u32 class_;
    u32 resource[6]; /* BAR values */
    struct pci_driver *driver;
    void *driver_data;
};

struct pci_driver {
    struct list_head node;
    const char *name;
    const struct pci_device_id *id_table;
    int (*probe)(struct pci_dev *pdev, const struct pci_device_id *id);
    void (*remove)(struct pci_dev *pdev);
};

typedef int irqreturn_t;
typedef irqreturn_t (*irq_handler_t)(int irq, void *dev_id);
#define IRQ_HANDLED 1
#define IRQ_NONE 0
#define IRQF_SHARED 0x80

int pci_register_driver(struct pci_driver *driver);
void pci_unregister_driver(struct pci_driver *driver);

u32 pci_read_config_dword(struct pci_dev *dev, int where);
u16 pci_read_config_word(struct pci_dev *dev, int where);
u8 pci_read_config_byte(struct pci_dev *dev, int where);
void pci_write_config_dword(struct pci_dev *dev, int where, u32 value);
void pci_write_config_word(struct pci_dev *dev, int where, u16 value);
void pci_write_config_byte(struct pci_dev *dev, int where, u8 value);

int pci_enable_device(struct pci_dev *dev);
void pci_disable_device(struct pci_dev *dev);
void pci_set_master(struct pci_dev *dev);
int pci_request_regions(struct pci_dev *dev, const char *name);
void pci_release_regions(struct pci_dev *dev);

void *pci_iomap(struct pci_dev *dev, int bar, unsigned long maxlen);
void pci_iounmap(struct pci_dev *dev, void *addr);

int pci_alloc_irq_vectors(struct pci_dev *dev, unsigned int min_vecs,
                         unsigned int max_vecs, unsigned long flags);
void pci_free_irq_vectors(struct pci_dev *dev);
#define PCI_IRQ_ALL_TYPES 0
#define PCI_IRQ_LEGACY 0
#define PCI_IRQ_MSI 0
#define pci_irq_vector(dev, nr) ((dev)->irq)

int request_irq(unsigned int irq, irq_handler_t handler,
                unsigned long flags, const char *name, void *dev);
void free_irq(unsigned int irq, void *dev);

static inline void *pci_get_drvdata(struct pci_dev *dev)
{
    return dev->driver_data;
}

static inline void pci_set_drvdata(struct pci_dev *dev, void *data)
{
    dev->driver_data = data;
}

#define PCI_VENDOR_ID 0x00
#define PCI_DEVICE_ID 0x02
#define PCI_COMMAND 0x04
#define PCI_COMMAND_IO 0x1
#define PCI_COMMAND_MEMORY 0x2
#define PCI_COMMAND_MASTER 0x4
#define PCI_CLASS_DEVICE 0x0a
#define PCI_HEADER_TYPE 0x0e
#define PCI_INTERRUPT_LINE 0x3c
#define PCI_BASE_ADDRESS_0 0x10

#define pci_resource_start(dev, bar) ((dev)->resource[bar] & ~0xFull)
#define pci_resource_len(dev, bar) 0x1000ul /* BAR sizing not implemented */
