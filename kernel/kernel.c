#include <stdint.h>
#include "platform.h"
#include "ramfb.h"
#include "uart.h"
#include "version.h"
#include "virtio_kbd.h"
#include "virtio_net.h"
#include "bs_net.h"
#include "../ui/companion.h"
#include "../ui/watch_shell.h"

#define UART0_DR     ((volatile uint32_t *)0x09000000ULL)
#define UART0_FR     ((volatile uint32_t *)0x09000018ULL)
#define UART0_CR     ((volatile uint32_t *)0x09000030ULL)
#define UART_FR_RXFE (1u << 4)
#define UART_FR_TXFF (1u << 5)

void uart_init(void) {
    *UART0_CR = 0x0u;
    *UART0_CR = (1u << 0) | (1u << 8) | (1u << 9);
}

void uart_putc(char c) {
    if (c == '\n') uart_putc('\r');
    while (*UART0_FR & UART_FR_TXFF) {}
    *UART0_DR = (uint32_t)c;
}

void uart_puts(const char *s) {
    while (*s) uart_putc(*s++);
}

int uart_getc_nonblocking(void) {
    if (*UART0_FR & UART_FR_RXFE) return -1;
    return (int)(*UART0_DR & 0xFFu);
}

static int network_start(void) {
    static const bs_net_nic_ops_t ops = {
        .send_frame = virtio_net_send,
        .recv_frame = virtio_net_recv,
        .get_mac = virtio_net_get_mac,
        .log = uart_puts,
    };
    if (virtio_net_init() != 0) return 0;
    bs_net_init(&ops);
    return 1;
}

static void poll_keys(void) {
    int ch;
    /* One keystroke is several virtio events, and most of them return -1, so
     * drain the whole 16-entry queue each time. */
    for (int i = 0; i < 16; i++) {
        ch = virtio_kbd_poll_key();
        if (ch < 0) ch = uart_getc_nonblocking();
        if (ch < 0) continue;
        if (ch == 'q' || ch == 'Q') {
            uart_puts("\n[WatchOS] Shutting down...\n");
            plat_power_off();
        }
        watch_shell_handle_key((char)ch);
    }
}

static void poll_companion(void) {
    static char buf[256];
    static companion_msg_t msg;
    /* 0 can mean "a packet that was not for us", so keep draining. */
    for (int i = 0; i < 16; i++) {
        uint32_t from = 0;
        int n = bs_net_udp_recv(COMPANION_PORT, buf, sizeof(buf) - 1, &from);
        if (n <= 0) continue;
        buf[n] = '\0';
        companion_parse(buf, &msg);
        uart_puts("[Companion UDP :5555] Received: ");
        uart_puts(buf);
        uart_puts("\n");
        watch_shell_on_companion_msg(&msg);
    }
}

void kmain(void) {
    uart_init();
    uart_puts("\n[BriansSoftwareWatchOS v" BWATCHOS_VERSION "] Booting...\n");
    plat_init();
    ramfb_init();
    virtio_kbd_init();

    /* Show the face before DHCP, which can take a moment. */
    watch_shell_init();
    watch_shell_update();

    int net_up = network_start();
    watch_shell_set_network(net_up);
    uart_puts("[WatchOS] Ready\n");

    for (;;) {
        if (net_up) poll_companion();
        poll_keys();
        watch_shell_update();
        plat_sleep_ms(10);
    }
}
