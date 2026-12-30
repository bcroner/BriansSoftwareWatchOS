#include <stdint.h>
#include "ramfb.h"
#include "uart.h"
#include "virtio_kbd.h"
#include "net.h"
#include "../deps/BriansSoftwareNet/include/bs_net.h"

#define UART0_DR     ((volatile uint32_t *)0x09000000ULL)
#define UART0_FR     ((volatile uint32_t *)0x09000018ULL)
#define UART0_CR     ((volatile uint32_t *)0x09000030ULL)
#define UART_FR_RXFE (1u << 4)

extern void watch_shell_init(void);
extern void watch_shell_handle_key(char key);
extern void watch_shell_on_companion_msg(const char *msg);
extern void watch_shell_tick(uint32_t tick);
extern void watch_shell_render_frame(uint32_t tick);

void uart_init(void) {
    *UART0_CR = 0x0u;
    *UART0_CR = (1u << 0) | (1u << 8) | (1u << 9);
}

void uart_putc(char c) {
    if (c == '\n') *UART0_DR = '\r';
    *UART0_DR = (uint32_t)c;
}

void uart_puts(const char *s) {
    while (*s) uart_putc(*s++);
}

int uart_getc_nonblocking(void) {
    if (*UART0_FR & UART_FR_RXFE) return -1;
    return (int)(*UART0_DR & 0xFFu);
}

void kmain(void) {
    uart_init();
    uart_puts("\n[BriansSoftwareWatchOS v0.5.0] Booting Companion-Synced WatchOS...\n");

    ramfb_init();
    virtio_kbd_init();
    net_init();

    watch_shell_init();
    watch_shell_render_frame(0);

    uint32_t tick = 0;
    uint32_t idle_spins = 0;
    char udp_buf[128];

    while (1) {
        uint32_t sender_ip = 0;
        int ulen = bs_net_udp_recv(5555, udp_buf, sizeof(udp_buf) - 1, &sender_ip);
        if (ulen > 0) {
            udp_buf[ulen] = '\0';
            uart_puts("[Companion UDP :5555] Received: ");
            uart_puts(udp_buf);
            uart_puts("\n");
            watch_shell_on_companion_msg(udp_buf);
            watch_shell_render_frame(tick);
        }

        int ch = virtio_kbd_poll_key();
        if (ch < 0) ch = uart_getc_nonblocking();

        if (ch >= 0) {
            if (ch == 'q' || ch == 'Q') {
                uart_puts("\n[WatchOS] Shutting down...\n");
                break;
            }
            watch_shell_handle_key((char)ch);
            watch_shell_render_frame(tick);
            idle_spins = 0;
        }

        idle_spins++;
        if (idle_spins >= 2500000) {
            idle_spins = 0;
            tick++;
            watch_shell_tick(tick);
            watch_shell_render_frame(tick);
        }
    }
}
