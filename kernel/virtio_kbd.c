#include "virtio_kbd.h"
#include "uart.h"
#include <stdint.h>

#define VIRTIO_MMIO_BASE    0x0a000000ULL
#define VIRTIO_MMIO_STRIDE  0x200ULL
#define VIRTIO_MMIO_SLOTS   32

#define REG_MAGIC           0x000
#define REG_VERSION         0x004
#define REG_DEVICE_ID       0x008
#define REG_DEV_FEAT        0x010
#define REG_DEV_FEAT_SEL    0x014
#define REG_DRV_FEAT        0x020
#define REG_DRV_FEAT_SEL    0x024
#define REG_GUEST_PAGE_SIZE 0x028
#define REG_QUEUE_SEL       0x030
#define REG_QUEUE_NUM_MAX   0x034
#define REG_QUEUE_NUM       0x038
#define REG_QUEUE_ALIGN     0x03c
#define REG_QUEUE_PFN       0x040
#define REG_QUEUE_READY     0x044
#define REG_QUEUE_NOTIFY    0x050
#define REG_INT_STATUS      0x060
#define REG_INT_ACK         0x064
#define REG_STATUS          0x070
#define REG_QUEUE_DESC_LOW  0x080
#define REG_QUEUE_DESC_HI   0x084
#define REG_QUEUE_DRV_LOW   0x090
#define REG_QUEUE_DRV_HI    0x094
#define REG_QUEUE_DEV_LOW   0x0a0
#define REG_QUEUE_DEV_HI    0x0a4

#define QSIZE 16

struct virtq_desc {
    uint64_t addr;
    uint32_t len;
    uint16_t flags;
    uint16_t next;
} __attribute__((packed));

struct virtq_avail {
    uint16_t flags;
    uint16_t idx;
    uint16_t ring[QSIZE];
} __attribute__((packed));

struct virtq_used_elem {
    uint32_t id;
    uint32_t len;
} __attribute__((packed));

struct virtq_used {
    uint16_t flags;
    uint16_t idx;
    struct virtq_used_elem ring[QSIZE];
} __attribute__((packed));

struct virtio_input_event {
    uint16_t type;
    uint16_t code;
    uint32_t value;
} __attribute__((packed));

static uintptr_t kbd_base = 0;
static uint16_t last_used_idx = 0;

/* Legacy v1 contiguous queue layout (4096-aligned) + v2 compatible */
static struct {
    struct virtq_desc  desc[QSIZE];
    struct virtq_avail avail;
    uint8_t pad[4096 - (sizeof(struct virtq_desc) * QSIZE + sizeof(struct virtq_avail))];
    struct virtq_used  used;
} __attribute__((aligned(4096))) vq;

static struct virtio_input_event events[QSIZE] __attribute__((aligned(16)));

static inline uint32_t mmio_read32(uintptr_t addr) {
    return *(volatile uint32_t *)addr;
}

static inline void mmio_write32(uintptr_t addr, uint32_t val) {
    *(volatile uint32_t *)addr = val;
}

void virtio_kbd_init(void) {
    uint32_t ver = 0;
    for (int i = 0; i < VIRTIO_MMIO_SLOTS; i++) {
        uintptr_t base = VIRTIO_MMIO_BASE + (uintptr_t)i * VIRTIO_MMIO_STRIDE;
        if (mmio_read32(base + REG_MAGIC) == 0x74726976u &&
            mmio_read32(base + REG_DEVICE_ID) == 18u) {
            kbd_base = base;
            ver = mmio_read32(base + REG_VERSION);
            break;
        }
    }
    if (!kbd_base) {
        uart_puts("[virtio-kbd] ERROR: device ID 18 not found\n");
        return;
    }

    mmio_write32(kbd_base + REG_STATUS, 0);
    mmio_write32(kbd_base + REG_STATUS, 1 | 2); /* ACKNOWLEDGE | DRIVER */

    if (ver == 1) {
        mmio_write32(kbd_base + REG_GUEST_PAGE_SIZE, 4096);
        mmio_write32(kbd_base + REG_QUEUE_SEL, 0);
        mmio_write32(kbd_base + REG_QUEUE_NUM, QSIZE);
        mmio_write32(kbd_base + REG_QUEUE_ALIGN, 4096);
        mmio_write32(kbd_base + REG_QUEUE_PFN, (uint32_t)((uintptr_t)&vq >> 12));
    } else {
        /* Negotiate VIRTIO_F_VERSION_1 (bit 32 -> word 1 bit 0) */
        mmio_write32(kbd_base + REG_DRV_FEAT_SEL, 0);
        mmio_write32(kbd_base + REG_DRV_FEAT, 0);
        mmio_write32(kbd_base + REG_DRV_FEAT_SEL, 1);
        mmio_write32(kbd_base + REG_DRV_FEAT, 1);

        mmio_write32(kbd_base + REG_STATUS, 1 | 2 | 8); /* FEATURES_OK */
        if (!(mmio_read32(kbd_base + REG_STATUS) & 8)) {
            uart_puts("[virtio-kbd] ERROR: FEATURES_OK rejected\n");
            kbd_base = 0;
            return;
        }

        mmio_write32(kbd_base + REG_QUEUE_SEL, 0);
        mmio_write32(kbd_base + REG_QUEUE_NUM, QSIZE);

        uint64_t d_addr = (uint64_t)(uintptr_t)&vq.desc[0];
        uint64_t a_addr = (uint64_t)(uintptr_t)&vq.avail;
        uint64_t u_addr = (uint64_t)(uintptr_t)&vq.used;

        mmio_write32(kbd_base + REG_QUEUE_DESC_LOW, (uint32_t)d_addr);
        mmio_write32(kbd_base + REG_QUEUE_DESC_HI,  (uint32_t)(d_addr >> 32));
        mmio_write32(kbd_base + REG_QUEUE_DRV_LOW,  (uint32_t)a_addr);
        mmio_write32(kbd_base + REG_QUEUE_DRV_HI,   (uint32_t)(a_addr >> 32));
        mmio_write32(kbd_base + REG_QUEUE_DEV_LOW,  (uint32_t)u_addr);
        mmio_write32(kbd_base + REG_QUEUE_DEV_HI,   (uint32_t)(u_addr >> 32));
        mmio_write32(kbd_base + REG_QUEUE_READY, 1);
    }

    for (uint16_t i = 0; i < QSIZE; i++) {
        vq.desc[i].addr  = (uint64_t)(uintptr_t)&events[i];
        vq.desc[i].len   = sizeof(struct virtio_input_event);
        vq.desc[i].flags = 2; /* VIRTQ_DESC_F_WRITE */
        vq.desc[i].next  = 0;
        vq.avail.ring[i] = i;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    vq.avail.idx = QSIZE;
    __asm__ volatile("dsb sy" ::: "memory");

    mmio_write32(kbd_base + REG_STATUS, (ver == 1) ? (1 | 2 | 4) : (1 | 2 | 8 | 4));
    mmio_write32(kbd_base + REG_QUEUE_NOTIFY, 0);
    uart_puts("[virtio-kbd] Ready! Click QEMU window and press Space / Up / Down / W / S\n");
}

int virtio_kbd_poll_key(void) {
    if (!kbd_base) return -1;
    __asm__ volatile("dsb sy" ::: "memory");
    if (last_used_idx == vq.used.idx) return -1;

    uint16_t slot = last_used_idx % QSIZE;
    uint32_t id   = vq.used.ring[slot].id;
    uint16_t type = events[id].type;
    uint16_t code = events[id].code;
    uint32_t val  = events[id].value;

    vq.avail.ring[vq.avail.idx % QSIZE] = (uint16_t)id;
    __asm__ volatile("dsb sy" ::: "memory");
    vq.avail.idx++;
    last_used_idx++;
    __asm__ volatile("dsb sy" ::: "memory");
    mmio_write32(kbd_base + REG_QUEUE_NOTIFY, 0);

    uint32_t isr = mmio_read32(kbd_base + REG_INT_STATUS);
    if (isr) mmio_write32(kbd_base + REG_INT_ACK, isr);

    if (type == 1 && val == 1) {
        if (code == 57 || code == 15) return ' ';  /* Space / Tab */
        if (code == 17 || code == 103) return 'w'; /* W / Up Arrow */
        if (code == 31 || code == 108) return 's'; /* S / Down Arrow */
        if (code == 28) return '\r';               /* Enter */
        if (code == 16 || code == 1) return 'q';   /* Q / Esc */
    }
    return -1;
}
