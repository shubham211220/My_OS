#ifndef NET_H
#define NET_H
#include "../kernel.h"

/* Receive handler for UDP ports */
typedef void (*udp_rx_handler_t)(uint32_t src_ip, uint16_t src_port,
                                  const uint8_t* data, uint16_t len);

/* Init: ip/gw/mask in host byte order (0xC0A80101 = 192.168.1.1) */
bool     net_init(uint32_t ip, uint32_t gateway, uint32_t netmask);
uint32_t net_get_ip(void);
uint32_t net_ip_from_str(const char* dotted);
void     net_ip_to_str(uint32_t ip, char* buf);

/* ARP */
void arp_request(uint32_t target_ip);

/* IP */
void ip_send(uint32_t dst_ip, uint8_t protocol,
             const void* payload, uint16_t len);

/* UDP */
void udp_send(uint32_t dst_ip, uint16_t src_port, uint16_t dst_port,
              const void* payload, uint16_t len);
void udp_listen(uint16_t port, udp_rx_handler_t handler);

#endif
