#include "net.h"
#include "virtio_net.h"
#include "uart.h"

static net_config_t cfg;
static uint8_t rx_pkt[1600];
static uint8_t tx_pkt[1600];

static inline uint16_t htons(uint16_t x) { return (uint16_t)((x >> 8) | (x << 8)); }
static inline uint16_t ntohs(uint16_t x) { return htons(x); }
static inline uint32_t htonl(uint32_t x) {
    return ((x & 0xff000000u) >> 24) | ((x & 0x00ff0000u) >> 8) |
           ((x & 0x0000ff00u) << 8)  | ((x & 0x000000ffu) << 24);
}
static inline uint32_t ntohl(uint32_t x) { return htonl(x); }

static void mem_cpy(void *d, const void *s, int n) {
    uint8_t *dp = (uint8_t *)d;
    const uint8_t *sp = (const uint8_t *)s;
    for (int i = 0; i < n; i++) dp[i] = sp[i];
}

static void mem_set(void *d, uint8_t v, int n) {
    uint8_t *dp = (uint8_t *)d;
    for (int i = 0; i < n; i++) dp[i] = v;
}

void net_format_ip(uint32_t ip, char *buf) {
    int pos = 0;
    for (int oct = 3; oct >= 0; oct--) {
        uint8_t v = (uint8_t)((ip >> (oct * 8)) & 0xFFu);
        if (v >= 100) {
            buf[pos++] = (char)('0' + (v / 100));
            v %= 100;
            buf[pos++] = (char)('0' + (v / 10));
            buf[pos++] = (char)('0' + (v % 10));
        } else if (v >= 10) {
            buf[pos++] = (char)('0' + (v / 10));
            buf[pos++] = (char)('0' + (v % 10));
        } else {
            buf[pos++] = (char)('0' + v);
        }
        if (oct > 0) buf[pos++] = '.';
    }
    buf[pos] = '\0';
}

static uint16_t ip_checksum(const void *data, int len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t sum = 0;
    for (int i = 0; i + 1 < len; i += 2) {
        sum += ((uint32_t)p[i] << 8) | p[i + 1];
    }
    if (len & 1) sum += ((uint32_t)p[len - 1] << 8);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

static uint16_t l4_checksum(uint32_t src_ip, uint32_t dst_ip, uint8_t proto, const uint8_t *seg, int len) {
    uint32_t sum = 0;
    sum += (src_ip >> 16) & 0xFFFFu;
    sum += src_ip & 0xFFFFu;
    sum += (dst_ip >> 16) & 0xFFFFu;
    sum += dst_ip & 0xFFFFu;
    sum += (uint32_t)proto;
    sum += (uint32_t)len;
    for (int i = 0; i + 1 < len; i += 2) {
        sum += ((uint32_t)seg[i] << 8) | seg[i + 1];
    }
    if (len & 1) sum += ((uint32_t)seg[len - 1] << 8);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)(~sum & 0xFFFFu);
}

static void send_arp_reply(const uint8_t target_mac[6], uint32_t target_ip) {
    mem_cpy(tx_pkt, target_mac, 6);
    mem_cpy(tx_pkt + 6, cfg.mac, 6);
    tx_pkt[12] = 0x08; tx_pkt[13] = 0x06;
    uint8_t *a = tx_pkt + 14;
    a[0] = 0; a[1] = 1; a[2] = 0x08; a[3] = 0x00;
    a[4] = 6; a[5] = 4; a[6] = 0; a[7] = 2;
    mem_cpy(a + 8, cfg.mac, 6);
    uint32_t sip = htonl(cfg.local_ip);
    uint32_t tip = htonl(target_ip);
    mem_cpy(a + 14, &sip, 4);
    mem_cpy(a + 18, target_mac, 6);
    mem_cpy(a + 24, &tip, 4);
    virtio_net_send(tx_pkt, 42);
}

static int resolve_arp(uint32_t target_ip, uint8_t out_mac[6]) {
    for (int attempt = 0; attempt < 3; attempt++) {
        mem_set(tx_pkt, 0xFF, 6);
        mem_cpy(tx_pkt + 6, cfg.mac, 6);
        tx_pkt[12] = 0x08; tx_pkt[13] = 0x06;
        uint8_t *a = tx_pkt + 14;
        a[0] = 0; a[1] = 1; a[2] = 0x08; a[3] = 0x00;
        a[4] = 6; a[5] = 4; a[6] = 0; a[7] = 1;
        mem_cpy(a + 8, cfg.mac, 6);
        uint32_t sip = htonl(cfg.local_ip);
        uint32_t tip = htonl(target_ip);
        mem_cpy(a + 14, &sip, 4);
        mem_set(a + 18, 0, 6);
        mem_cpy(a + 24, &tip, 4);
        virtio_net_send(tx_pkt, 42);

        for (int spin = 0; spin < 400000; spin++) {
            int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
            if (n >= 42 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x06) {
                uint16_t op = (uint16_t)((rx_pkt[20] << 8) | rx_pkt[21]);
                uint32_t psip;
                mem_cpy(&psip, rx_pkt + 28, 4);
                if (op == 2 && ntohl(psip) == target_ip) {
                    mem_cpy(out_mac, rx_pkt + 22, 6);
                    return 0;
                }
            }
        }
    }
    return -1;
}

static void send_udp(const uint8_t dst_mac[6], uint32_t src_ip, uint32_t dst_ip,
                     uint16_t src_port, uint16_t dst_port, const uint8_t *payload, int plen) {
    mem_cpy(tx_pkt, dst_mac, 6);
    mem_cpy(tx_pkt + 6, cfg.mac, 6);
    tx_pkt[12] = 0x08; tx_pkt[13] = 0x00;

    uint8_t *ip = tx_pkt + 14;
    int ip_len = 20 + 8 + plen;
    mem_set(ip, 0, 20);
    ip[0] = 0x45;
    ip[2] = (uint8_t)(ip_len >> 8);
    ip[3] = (uint8_t)(ip_len & 0xFF);
    ip[8] = 64;
    ip[9] = 17;
    uint32_t s_be = htonl(src_ip), d_be = htonl(dst_ip);
    mem_cpy(ip + 12, &s_be, 4);
    mem_cpy(ip + 16, &d_be, 4);
    uint16_t csum = htons(ip_checksum(ip, 20));
    mem_cpy(ip + 10, &csum, 2);

    uint8_t *udp = ip + 20;
    int udp_len = 8 + plen;
    uint16_t sp = htons(src_port), dp = htons(dst_port), ul = htons((uint16_t)udp_len);
    mem_cpy(udp + 0, &sp, 2);
    mem_cpy(udp + 2, &dp, 2);
    mem_cpy(udp + 4, &ul, 2);
    udp[6] = 0; udp[7] = 0;
    mem_cpy(udp + 8, payload, plen);

    virtio_net_send(tx_pkt, (uint32_t)(14 + ip_len));
}

void net_poll(void) {
    int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
    if (n >= 42 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x06) {
        uint16_t op = (uint16_t)((rx_pkt[20] << 8) | rx_pkt[21]);
        uint32_t tpa, spa;
        mem_cpy(&spa, rx_pkt + 28, 4);
        mem_cpy(&tpa, rx_pkt + 38, 4);
        if (op == 1 && ntohl(tpa) == cfg.local_ip) {
            send_arp_reply(rx_pkt + 22, ntohl(spa));
        }
    }
}

int net_dhcp_discover(void) {
    static uint8_t dhcp[300];
    mem_set(dhcp, 0, sizeof(dhcp));
    dhcp[0] = 1; dhcp[1] = 1; dhcp[2] = 6;
    dhcp[4] = 0x42; dhcp[5] = 0x57; dhcp[6] = 0x4F; dhcp[7] = 0x53;
    dhcp[10] = 0x80;
    mem_cpy(dhcp + 28, cfg.mac, 6);
    dhcp[236] = 99; dhcp[237] = 130; dhcp[238] = 83; dhcp[239] = 99;
    dhcp[240] = 53; dhcp[241] = 1; dhcp[242] = 1;
    dhcp[243] = 255;

    uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    send_udp(bcast, 0x00000000u, 0xFFFFFFFFu, 68, 67, dhcp, 260);

    uint32_t offered_ip = 0, server_ip = 0;
    for (int spin = 0; spin < 800000; spin++) {
        int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
        if (n >= 282 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x00 && rx_pkt[23] == 17) {
            uint16_t dport = (uint16_t)((rx_pkt[36] << 8) | rx_pkt[37]);
            if (dport == 68) {
                uint8_t *bp = rx_pkt + 42;
                mem_cpy(&offered_ip, bp + 16, 4);
                offered_ip = ntohl(offered_ip);
                int idx = 240;
                while (idx < n - 42 && bp[idx] != 255) {
                    uint8_t opt = bp[idx];
                    uint8_t olen = bp[idx + 1];
                    if (opt == 3 && olen >= 4) { uint32_t g; mem_cpy(&g, bp + idx + 2, 4); cfg.gateway_ip = ntohl(g); }
                    if (opt == 6 && olen >= 4) { uint32_t d; mem_cpy(&d, bp + idx + 2, 4); cfg.dns_ip = ntohl(d); }
                    if (opt == 54 && olen >= 4) { mem_cpy(&server_ip, bp + idx + 2, 4); server_ip = ntohl(server_ip); }
                    idx += 2 + olen;
                }
                break;
            }
        }
    }

    if (!offered_ip) return -1;

    mem_set(dhcp, 0, sizeof(dhcp));
    dhcp[0] = 1; dhcp[1] = 1; dhcp[2] = 6;
    dhcp[4] = 0x42; dhcp[5] = 0x57; dhcp[6] = 0x4F; dhcp[7] = 0x53;
    dhcp[10] = 0x80;
    mem_cpy(dhcp + 28, cfg.mac, 6);
    dhcp[236] = 99; dhcp[237] = 130; dhcp[238] = 83; dhcp[239] = 99;
    dhcp[240] = 53; dhcp[241] = 1; dhcp[242] = 3;
    dhcp[243] = 50; dhcp[244] = 4;
    uint32_t req_be = htonl(offered_ip);
    mem_cpy(dhcp + 245, &req_be, 4);
    dhcp[249] = 54; dhcp[250] = 4;
    uint32_t srv_be = htonl(server_ip ? server_ip : cfg.gateway_ip);
    mem_cpy(dhcp + 251, &srv_be, 4);
    dhcp[255] = 255;
    send_udp(bcast, 0x00000000u, 0xFFFFFFFFu, 68, 67, dhcp, 260);

    for (int spin = 0; spin < 600000; spin++) {
        int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
        if (n >= 282 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x00 && rx_pkt[23] == 17) {
            uint16_t dport = (uint16_t)((rx_pkt[36] << 8) | rx_pkt[37]);
            if (dport == 68) {
                cfg.local_ip = offered_ip;
                cfg.dhcp_bound = 1;
                break;
            }
        }
    }

    if (!cfg.dns_ip) cfg.dns_ip = 0x0A000203u;
    resolve_arp(cfg.gateway_ip, cfg.gw_mac);
    return cfg.dhcp_bound ? 0 : -1;
}

void net_init(void) {
    cfg.local_ip   = 0x0A00020Fu;
    cfg.gateway_ip = 0x0A000202u;
    cfg.dns_ip     = 0x0A000203u;
    cfg.dhcp_bound = 0;

    if (virtio_net_init() == 0) {
        virtio_net_get_mac(cfg.mac);
        if (net_dhcp_discover() == 0) {
            char ip_str[20];
            net_format_ip(cfg.local_ip, ip_str);
            uart_puts("[net] DHCP bound IP: ");
            uart_puts(ip_str);
            uart_puts("\n");
        } else {
            resolve_arp(cfg.gateway_ip, cfg.gw_mac);
            uart_puts("[net] Using static QEMU SLIRP fallback 10.0.2.15\n");
        }
    }
}

const net_config_t *net_get_config(void) {
    return &cfg;
}

int net_dns_lookup(const char *hostname, uint32_t *out_ip) {
    uint8_t dns[512];
    mem_set(dns, 0, sizeof(dns));
    dns[0] = 0x13; dns[1] = 0x37;
    dns[2] = 0x01; dns[3] = 0x00;
    dns[4] = 0x00; dns[5] = 0x01;

    int pos = 12;
    const char *p = hostname;
    while (*p) {
        const char *dot = p;
        while (*dot && *dot != '.') dot++;
        int label_len = (int)(dot - p);
        dns[pos++] = (uint8_t)label_len;
        for (int i = 0; i < label_len; i++) dns[pos++] = (uint8_t)p[i];
        p = (*dot == '.') ? (dot + 1) : dot;
    }
    dns[pos++] = 0;
    dns[pos++] = 0; dns[pos++] = 1;
    dns[pos++] = 0; dns[pos++] = 1;

    uint8_t dst_mac[6];
    uint32_t next_hop = ((cfg.dns_ip & 0xFFFFFF00u) == (cfg.local_ip & 0xFFFFFF00u))
                        ? cfg.dns_ip : cfg.gateway_ip;
    if (resolve_arp(next_hop, dst_mac) != 0) {
        mem_cpy(dst_mac, cfg.gw_mac, 6);
    }

    send_udp(dst_mac, cfg.local_ip, cfg.dns_ip, 53042, 53, dns, pos);

    for (int spin = 0; spin < 40000000; spin++) {
        if (spin == 20000000) {
            send_udp(dst_mac, cfg.local_ip, cfg.dns_ip, 53042, 53, dns, pos);
        }
        int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
        if (n >= 54 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x00 && rx_pkt[23] == 17) {
            uint16_t dport = (uint16_t)((rx_pkt[36] << 8) | rx_pkt[37]);
            if (dport == 53042) {
                uint8_t *r = rx_pkt + 42;
                int rlen = n - 42;
                uint16_t ancount = (uint16_t)((r[6] << 8) | r[7]);
                if (ancount == 0) return -1;

                int idx = 12;
                while (idx < rlen && r[idx] != 0) {
                    if ((r[idx] & 0xC0) == 0xC0) { idx += 2; break; }
                    idx += 1 + r[idx];
                }
                if (r[idx] == 0) idx++;
                idx += 4;

                for (uint16_t a = 0; a < ancount && idx + 12 <= rlen; a++) {
                    if ((r[idx] & 0xC0) == 0xC0) idx += 2;
                    else { while (idx < rlen && r[idx] != 0) idx += 1 + r[idx]; idx++; }
                    uint16_t atype = (uint16_t)((r[idx] << 8) | r[idx + 1]);
                    uint16_t rdlen = (uint16_t)((r[idx + 8] << 8) | r[idx + 9]);
                    idx += 10;
                    if (atype == 1 && rdlen == 4 && idx + 4 <= rlen) {
                        uint32_t raw;
                        mem_cpy(&raw, r + idx, 4);
                        *out_ip = ntohl(raw);
                        return 0;
                    }
                    idx += rdlen;
                }
            }
        }
    }
    return -1;
}

static void send_tcp(const uint8_t dst_mac[6], uint32_t dst_ip, uint16_t sport, uint16_t dport,
                     uint32_t seq, uint32_t ack, uint8_t flags, const uint8_t *data, int dlen) {
    mem_cpy(tx_pkt, dst_mac, 6);
    mem_cpy(tx_pkt + 6, cfg.mac, 6);
    tx_pkt[12] = 0x08; tx_pkt[13] = 0x00;

    uint8_t *ip = tx_pkt + 14;
    int tcp_len = 20 + dlen;
    int ip_len = 20 + tcp_len;
    mem_set(ip, 0, 20);
    ip[0] = 0x45;
    ip[2] = (uint8_t)(ip_len >> 8);
    ip[3] = (uint8_t)(ip_len & 0xFF);
    ip[8] = 64;
    ip[9] = 6;
    uint32_t s_be = htonl(cfg.local_ip), d_be = htonl(dst_ip);
    mem_cpy(ip + 12, &s_be, 4);
    mem_cpy(ip + 16, &d_be, 4);
    uint16_t icsum = htons(ip_checksum(ip, 20));
    mem_cpy(ip + 10, &icsum, 2);

    uint8_t *tcp = ip + 20;
    mem_set(tcp, 0, 20);
    uint16_t sp = htons(sport), dp = htons(dport), win = htons(32768);
    uint32_t sq = htonl(seq), ak = htonl(ack);
    mem_cpy(tcp + 0, &sp, 2);
    mem_cpy(tcp + 2, &dp, 2);
    mem_cpy(tcp + 4, &sq, 4);
    mem_cpy(tcp + 8, &ak, 4);
    tcp[12] = 0x50;
    tcp[13] = flags;
    mem_cpy(tcp + 14, &win, 2);
    if (dlen > 0) mem_cpy(tcp + 20, data, dlen);

    uint16_t tcsum = htons(l4_checksum(cfg.local_ip, dst_ip, 6, tcp, tcp_len));
    mem_cpy(tcp + 16, &tcsum, 2);

    virtio_net_send(tx_pkt, (uint32_t)(14 + ip_len));
}

int net_http_get(const char *host, const char *path, char *out_body, int max_body) {
    uint32_t remote_ip = 0;
    if (net_dns_lookup(host, &remote_ip) != 0) return -1;

    uint8_t dst_mac[6];
    if (resolve_arp(cfg.gateway_ip, dst_mac) != 0) mem_cpy(dst_mac, cfg.gw_mac, 6);

    uint16_t sport = 49152;
    uint32_t seq = 0x10002000u;
    uint32_t ack = 0;

    send_tcp(dst_mac, remote_ip, sport, 80, seq, 0, 0x02, 0, 0);
    seq++;

    int connected = 0;
    for (int spin = 0; spin < 30000000; spin++) {
        int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
        if (n >= 54 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x00 && rx_pkt[23] == 6) {
            uint8_t *tcp = rx_pkt + 34;
            uint16_t dp = (uint16_t)((tcp[2] << 8) | tcp[3]);
            if (dp == sport && (tcp[13] & 0x12) == 0x12) {
                uint32_t srv_seq;
                mem_cpy(&srv_seq, tcp + 4, 4);
                ack = ntohl(srv_seq) + 1;
                send_tcp(dst_mac, remote_ip, sport, 80, seq, ack, 0x10, 0, 0);
                connected = 1;
                break;
            }
        }
    }
    if (!connected) return -2;

    char req[512];
    int rpos = 0;
    const char *p1 = "GET ";
    const char *p2 = " HTTP/1.0\r\nHost: ";
    const char *p3 = "\r\nUser-Agent: BriansWatchOS/0.3\r\nConnection: close\r\n\r\n";
    while (*p1) req[rpos++] = *p1++;
    while (*path) req[rpos++] = *path++;
    while (*p2) req[rpos++] = *p2++;
    while (*host) req[rpos++] = *host++;
    while (*p3) req[rpos++] = *p3++;

    send_tcp(dst_mac, remote_ip, sport, 80, seq, ack, 0x18, (const uint8_t *)req, rpos);
    seq += (uint32_t)rpos;

    int total_rx = 0;
    for (int spin = 0; spin < 30000000 && total_rx < max_body - 1; spin++) {
        int n = virtio_net_recv(rx_pkt, sizeof(rx_pkt));
        if (n >= 54 && rx_pkt[12] == 0x08 && rx_pkt[13] == 0x00 && rx_pkt[23] == 6) {
            uint8_t *ip = rx_pkt + 14;
            int ip_total = (ip[2] << 8) | ip[3];
            uint8_t *tcp = ip + 20;
            uint16_t dp = (uint16_t)((tcp[2] << 8) | tcp[3]);
            if (dp == sport) {
                int hdr_len = ((tcp[12] >> 4) & 0xF) * 4;
                int payload_len = ip_total - 20 - hdr_len;
                uint8_t flags = tcp[13];
                if (payload_len > 0) {
                    int copy_n = payload_len;
                    if (total_rx + copy_n >= max_body - 1) copy_n = max_body - 1 - total_rx;
                    mem_cpy(out_body + total_rx, tcp + hdr_len, copy_n);
                    total_rx += copy_n;
                    ack += (uint32_t)payload_len;
                    send_tcp(dst_mac, remote_ip, sport, 80, seq, ack, 0x10, 0, 0);
                }
                if (flags & 0x01) {
                    ack++;
                    send_tcp(dst_mac, remote_ip, sport, 80, seq, ack, 0x11, 0, 0);
                    break;
                }
            }
        }
    }
    out_body[total_rx] = '\0';
    return total_rx;
}
