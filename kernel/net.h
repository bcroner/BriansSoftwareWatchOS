#ifndef NET_H
#define NET_H

#include <stdint.h>

typedef struct {
    uint32_t local_ip;
    uint32_t gateway_ip;
    uint32_t dns_ip;
    uint8_t  mac[6];
    uint8_t  gw_mac[6];
    int      dhcp_bound;
} net_config_t;

void net_init(void);
void net_poll(void);
const net_config_t *net_get_config(void);
int  net_dhcp_discover(void);
int  net_dns_lookup(const char *hostname, uint32_t *out_ip);
int  net_http_get(const char *host, const char *path, char *out_body, int max_body);
void net_format_ip(uint32_t ip, char *buf);

#endif
