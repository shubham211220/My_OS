/*
 * MyOS — Network Stack
 * File: kernel/net/net.c
 *
 * ═══════════════════════════════════════════════════════════
 * THE NETWORK STACK (OSI model → our implementation):
 *
 *   Layer 7 Application  →  (future: HTTP, DNS, DHCP)
 *   Layer 4 Transport    →  UDP  (net/udp.c — in this file)
 *   Layer 3 Network      →  IP + ICMP  (net/ip.c — in this file)
 *   Layer 2 Data Link    →  Ethernet + ARP  (net/arp.c — this file)
 *   Layer 1 Physical     →  RTL8139 driver
 *
 * PACKET FLOW (Transmit):
 *   udp_send() → ip_send() → eth_send() → rtl8139_send()
 *
 * PACKET FLOW (Receive):
 *   rtl8139_irq → net_receive() → [check EtherType]
 *     0x0806 ARP → arp_handle()
 *     0x0800 IP  → ip_receive()
 *       protocol 1 (ICMP) → icmp_receive()
 *       protocol 17 (UDP) → udp_receive()
 *
 * ═══════════════════════════════════════════════════════════
 * ETHERNET FRAME:
 *
 *   Destination MAC [6]
 *   Source MAC      [6]
 *   EtherType       [2]   0x0800=IPv4  0x0806=ARP
 *   Payload         [up to 1500]
 *
 * IP PACKET (IPv4):
 *   Version+IHL  [1]   Usually 0x45 (ver=4, IHL=5 × 4 = 20 byte header)
 *   DSCP/ECN     [1]
 *   Total Length [2]   Header + payload
 *   Identification [2]
 *   Flags+Fragment [2]
 *   TTL          [1]   Time to live (decremented by each router)
 *   Protocol     [1]   1=ICMP, 6=TCP, 17=UDP
 *   Header CSum  [2]   One's complement checksum of header only
 *   Source IP    [4]
 *   Dest IP      [4]
 *   Payload
 *
 * UDP DATAGRAM:
 *   Source Port  [2]
 *   Dest Port    [2]
 *   Length       [2]   Header (8 bytes) + payload
 *   Checksum     [2]   Optional (0 = disabled)
 *   Payload
 *
 * ICMP MESSAGE:
 *   Type         [1]   8=Echo Request, 0=Echo Reply
 *   Code         [1]   Usually 0
 *   Checksum     [2]
 *   Identifier   [2]   Echo identifier
 *   Sequence     [2]   Echo sequence number
 *   Payload      (arbitrary, we copy back the same data)
 *
 * ARP PACKET:
 *   HType [2]    1 = Ethernet
 *   PType [2]    0x0800 = IPv4
 *   HLen  [1]    6 (MAC address length)
 *   PLen  [1]    4 (IP address length)
 *   Op    [2]    1=Request, 2=Reply
 *   SHA   [6]    Sender Hardware Address (MAC)
 *   SPA   [4]    Sender Protocol Address (IP)
 *   THA   [6]    Target Hardware Address (MAC)
 *   TPA   [4]    Target Protocol Address (IP)
 */

#include "net.h"
#include "../drivers/rtl8139.h"
#include "../kernel.h"
#include "../memory/heap.h"

/* ── Byte-order helpers (network = big-endian, x86 = little-endian) */
/*
 * Network protocols store multi-byte values in BIG-ENDIAN order
 * (most significant byte first). x86 is LITTLE-ENDIAN (LSB first).
 * We must swap bytes when reading/writing network data.
 *
 * htons = "host to network short" (16-bit)
 * ntohs = "network to host short"
 * htonl = "host to network long"  (32-bit)
 * ntohl = "network to host long"
 */
static inline uint16_t htons(uint16_t v) {
    return (uint16_t)((v << 8) | (v >> 8));
}
static inline uint16_t ntohs(uint16_t v) { return htons(v); }
static inline uint32_t htonl(uint32_t v) {
    return ((v & 0xFF000000) >> 24) |
           ((v & 0x00FF0000) >>  8) |
           ((v & 0x0000FF00) <<  8) |
           ((v & 0x000000FF) << 24);
}
static inline uint32_t ntohl(uint32_t v) { return htonl(v); }

/* ── Configuration ───────────────────────────────────────────── */
static uint32_t  our_ip    = 0;         /* Our IP address (network byte order) */
static uint32_t  gateway   = 0;         /* Default gateway IP                   */
static uint32_t  netmask   = 0;         /* Network mask                         */
static const uint8_t* our_mac = NULL;   /* Our MAC (from RTL8139)               */

/* ── IP ID counter ───────────────────────────────────────────── */
static uint16_t ip_id = 1;

/* ═══════════════════════════════════════════════════════════
 * ETHERNET LAYER
 * ═══════════════════════════════════════════════════════════ */

#define ETH_ALEN     6
#define ETHERTYPE_IP  0x0800
#define ETHERTYPE_ARP 0x0806

typedef struct {
    uint8_t  dst[6];
    uint8_t  src[6];
    uint16_t ethertype;     /* Big-endian */
} __attribute__((packed)) eth_header_t;

static const uint8_t BROADCAST_MAC[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};

/* ── eth_send: Build and send an Ethernet frame ─────────────── */
static void eth_send(const uint8_t* dst_mac, uint16_t ethertype,
                     const void* payload, uint16_t payload_len) {
    static uint8_t frame[1514];
    eth_header_t* eth = (eth_header_t*)frame;

    for (int i = 0; i < 6; i++) eth->dst[i] = dst_mac[i];
    for (int i = 0; i < 6; i++) eth->src[i] = our_mac[i];
    eth->ethertype = htons(ethertype);

    const uint8_t* p = (const uint8_t*)payload;
    for (uint16_t i = 0; i < payload_len; i++) frame[sizeof(eth_header_t) + i] = p[i];

    rtl8139_send(frame, (uint16_t)(sizeof(eth_header_t) + payload_len));
}

/* ═══════════════════════════════════════════════════════════
 * ARP LAYER
 * ═══════════════════════════════════════════════════════════ */

typedef struct {
    uint16_t htype;     /* Hardware type (1=Ethernet) */
    uint16_t ptype;     /* Protocol type (0x0800=IPv4)*/
    uint8_t  hlen;      /* Hardware addr length (6)   */
    uint8_t  plen;      /* Protocol addr length (4)   */
    uint16_t op;        /* 1=Request, 2=Reply         */
    uint8_t  sha[6];    /* Sender hardware addr (MAC) */
    uint8_t  spa[4];    /* Sender protocol addr (IP)  */
    uint8_t  tha[6];    /* Target hardware addr (MAC) */
    uint8_t  tpa[4];    /* Target protocol addr (IP)  */
} __attribute__((packed)) arp_packet_t;

/* ── Simple ARP cache (IP → MAC mapping) ───────────────────── */
#define ARP_CACHE_SIZE  16

typedef struct {
    uint32_t ip;        /* Network byte order */
    uint8_t  mac[6];
    bool     valid;
} arp_entry_t;

static arp_entry_t arp_cache[ARP_CACHE_SIZE];

static void arp_cache_insert(uint32_t ip, const uint8_t* mac_addr) {
    /* Overwrite existing entry or find empty slot */
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (!arp_cache[i].valid || arp_cache[i].ip == ip) {
            arp_cache[i].ip    = ip;
            arp_cache[i].valid = true;
            for (int j = 0; j < 6; j++) arp_cache[i].mac[j] = mac_addr[j];
            return;
        }
    }
}

static const uint8_t* arp_cache_lookup(uint32_t ip) {
    for (int i = 0; i < ARP_CACHE_SIZE; i++) {
        if (arp_cache[i].valid && arp_cache[i].ip == ip)
            return arp_cache[i].mac;
    }
    return NULL;
}

/* ── arp_request: Send "who has IP? tell us" ────────────────── */
void arp_request(uint32_t target_ip) {
    arp_packet_t pkt;
    pkt.htype = htons(1);
    pkt.ptype = htons(ETHERTYPE_IP);
    pkt.hlen  = 6;
    pkt.plen  = 4;
    pkt.op    = htons(1);   /* Request */

    for (int i = 0; i < 6; i++) pkt.sha[i] = our_mac[i];
    pkt.spa[0] = (our_ip >>  0) & 0xFF;
    pkt.spa[1] = (our_ip >>  8) & 0xFF;
    pkt.spa[2] = (our_ip >> 16) & 0xFF;
    pkt.spa[3] = (our_ip >> 24) & 0xFF;

    for (int i = 0; i < 6; i++) pkt.tha[i] = 0;
    pkt.tpa[0] = (target_ip >>  0) & 0xFF;
    pkt.tpa[1] = (target_ip >>  8) & 0xFF;
    pkt.tpa[2] = (target_ip >> 16) & 0xFF;
    pkt.tpa[3] = (target_ip >> 24) & 0xFF;

    eth_send(BROADCAST_MAC, ETHERTYPE_ARP, &pkt, sizeof(pkt));
}

/* ── arp_handle: Process incoming ARP packet ────────────────── */
static void arp_handle(const uint8_t* data, uint16_t len) {
    if (len < (uint16_t)sizeof(arp_packet_t)) return;
    const arp_packet_t* pkt = (const arp_packet_t*)data;

    if (ntohs(pkt->htype) != 1 || ntohs(pkt->ptype) != ETHERTYPE_IP) return;

    /* Learn sender's IP→MAC mapping */
    uint32_t sender_ip;
    sender_ip  = (uint32_t)pkt->spa[0];
    sender_ip |= (uint32_t)pkt->spa[1] << 8;
    sender_ip |= (uint32_t)pkt->spa[2] << 16;
    sender_ip |= (uint32_t)pkt->spa[3] << 24;
    arp_cache_insert(sender_ip, pkt->sha);

    /* If it's a request for OUR IP, send a reply */
    uint32_t target_ip;
    target_ip  = (uint32_t)pkt->tpa[0];
    target_ip |= (uint32_t)pkt->tpa[1] << 8;
    target_ip |= (uint32_t)pkt->tpa[2] << 16;
    target_ip |= (uint32_t)pkt->tpa[3] << 24;

    if (ntohs(pkt->op) == 1 && target_ip == our_ip) {
        arp_packet_t reply;
        reply.htype = htons(1);
        reply.ptype = htons(ETHERTYPE_IP);
        reply.hlen  = 6;
        reply.plen  = 4;
        reply.op    = htons(2);     /* Reply */
        for (int i = 0; i < 6; i++) reply.sha[i] = our_mac[i];
        reply.spa[0] = (our_ip >>  0) & 0xFF;
        reply.spa[1] = (our_ip >>  8) & 0xFF;
        reply.spa[2] = (our_ip >> 16) & 0xFF;
        reply.spa[3] = (our_ip >> 24) & 0xFF;
        for (int i = 0; i < 6; i++) reply.tha[i] = pkt->sha[i];
        reply.tpa[0] = pkt->spa[0];
        reply.tpa[1] = pkt->spa[1];
        reply.tpa[2] = pkt->spa[2];
        reply.tpa[3] = pkt->spa[3];
        eth_send(pkt->sha, ETHERTYPE_ARP, &reply, sizeof(reply));
    }
}

/* ═══════════════════════════════════════════════════════════
 * IP + ICMP LAYER
 * ═══════════════════════════════════════════════════════════ */

typedef struct {
    uint8_t  ver_ihl;   /* 0x45: version=4, IHL=5 (20 byte header) */
    uint8_t  tos;
    uint16_t tot_len;   /* Total length including header            */
    uint16_t id;
    uint16_t frag_off;
    uint8_t  ttl;
    uint8_t  protocol;  /* 1=ICMP, 17=UDP                          */
    uint16_t checksum;
    uint32_t src_ip;
    uint32_t dst_ip;
} __attribute__((packed)) ip_header_t;

#define IP_PROTO_ICMP   1
#define IP_PROTO_UDP    17

/* ── ip_checksum: One's complement checksum ─────────────────── */
/*
 * The Internet Checksum (RFC 1071):
 *   1. Sum all 16-bit words in the header
 *   2. Add carry bits back into the sum
 *   3. Take one's complement (bitwise NOT)
 *   4. Result = 0 means valid; if sending, result goes in checksum field
 *
 * This same algorithm is used for IP, ICMP, and TCP/UDP headers.
 */
static uint16_t ip_checksum(const void* data, uint16_t len) {
    const uint16_t* ptr = (const uint16_t*)data;
    uint32_t sum = 0;
    while (len > 1) { sum += *ptr++; len -= 2; }
    if (len) sum += *(const uint8_t*)ptr;   /* Odd byte */
    /* Fold 32-bit sum into 16 bits */
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (uint16_t)~sum;
}

/* ── ip_send: Build and send an IP packet ────────────────────── */
void ip_send(uint32_t dst_ip, uint8_t protocol,
             const void* payload, uint16_t payload_len) {
    static uint8_t packet[1500];
    ip_header_t* iph = (ip_header_t*)packet;

    iph->ver_ihl  = 0x45;   /* IPv4, 20-byte header */
    iph->tos      = 0;
    iph->tot_len  = htons((uint16_t)(sizeof(ip_header_t) + payload_len));
    iph->id       = htons(ip_id++);
    iph->frag_off = 0;
    iph->ttl      = 64;
    iph->protocol = protocol;
    iph->checksum = 0;
    iph->src_ip   = our_ip;
    iph->dst_ip   = dst_ip;
    iph->checksum = ip_checksum(iph, sizeof(ip_header_t));

    const uint8_t* pl = (const uint8_t*)payload;
    for (uint16_t i = 0; i < payload_len; i++)
        packet[sizeof(ip_header_t) + i] = pl[i];

    /* Find the destination MAC via ARP cache */
    const uint8_t* dst_mac = arp_cache_lookup(dst_ip);
    if (!dst_mac) {
        /* No ARP entry — send ARP request and drop this packet */
        /* (In a real OS we'd queue the packet and retry) */
        arp_request(dst_ip);
        return;
    }

    eth_send(dst_mac, ETHERTYPE_IP, packet,
             (uint16_t)(sizeof(ip_header_t) + payload_len));
}

/* ── icmp_receive: Handle incoming ICMP packet ───────────────── */

typedef struct {
    uint8_t  type;
    uint8_t  code;
    uint16_t checksum;
    uint16_t id;
    uint16_t seq;
} __attribute__((packed)) icmp_header_t;

#define ICMP_ECHO_REQUEST  8
#define ICMP_ECHO_REPLY    0

static void icmp_receive(uint32_t src_ip, const uint8_t* data, uint16_t len) {
    if (len < (uint16_t)sizeof(icmp_header_t)) return;
    const icmp_header_t* icmph = (const icmp_header_t*)data;

    if (icmph->type == ICMP_ECHO_REQUEST) {
        /* Build ICMP Echo Reply */
        static uint8_t reply_buf[1500];
        icmp_header_t* reply = (icmp_header_t*)reply_buf;
        reply->type     = ICMP_ECHO_REPLY;
        reply->code     = 0;
        reply->checksum = 0;
        reply->id       = icmph->id;
        reply->seq      = icmph->seq;

        /* Copy payload (ping data) */
        uint16_t payload_len = len - sizeof(icmp_header_t);
        const uint8_t* ping_data = data + sizeof(icmp_header_t);
        for (uint16_t i = 0; i < payload_len; i++)
            reply_buf[sizeof(icmp_header_t) + i] = ping_data[i];

        reply->checksum = ip_checksum(reply_buf, len);

        vga_puts_color("  [NET] ", VGA_LGREEN);
        vga_puts("Ping from ");
        uint8_t* ip_b = (uint8_t*)&src_ip;
        vga_put_int(ip_b[0]); vga_putchar('.');
        vga_put_int(ip_b[1]); vga_putchar('.');
        vga_put_int(ip_b[2]); vga_putchar('.');
        vga_put_int(ip_b[3]);
        vga_puts(" — sending pong\n");

        ip_send(src_ip, IP_PROTO_ICMP, reply_buf, len);
    }
}

/* ═══════════════════════════════════════════════════════════
 * UDP LAYER
 * ═══════════════════════════════════════════════════════════ */

typedef struct {
    uint16_t src_port;
    uint16_t dst_port;
    uint16_t length;    /* Header (8) + payload */
    uint16_t checksum;  /* 0 = disabled          */
} __attribute__((packed)) udp_header_t;

/* UDP receive callbacks — up to 16 registered ports */
#define UDP_MAX_LISTENERS 16

typedef struct {
    uint16_t         port;
    udp_rx_handler_t handler;
    bool             active;
} udp_listener_t;

static udp_listener_t udp_listeners[UDP_MAX_LISTENERS];

void udp_listen(uint16_t port, udp_rx_handler_t handler) {
    for (int i = 0; i < UDP_MAX_LISTENERS; i++) {
        if (!udp_listeners[i].active) {
            udp_listeners[i].port    = port;
            udp_listeners[i].handler = handler;
            udp_listeners[i].active  = true;
            return;
        }
    }
}

static void udp_receive(uint32_t src_ip, const uint8_t* data, uint16_t len) {
    if (len < (uint16_t)sizeof(udp_header_t)) return;
    const udp_header_t* udph = (const udp_header_t*)data;

    uint16_t dst_port = ntohs(udph->dst_port);
    uint16_t src_port = ntohs(udph->src_port);
    const uint8_t* payload = data + sizeof(udp_header_t);
    uint16_t payload_len   = ntohs(udph->length) - sizeof(udp_header_t);

    for (int i = 0; i < UDP_MAX_LISTENERS; i++) {
        if (udp_listeners[i].active && udp_listeners[i].port == dst_port) {
            udp_listeners[i].handler(src_ip, src_port, payload, payload_len);
            return;
        }
    }
}

/* ── udp_send: Send a UDP datagram ──────────────────────────── */
void udp_send(uint32_t dst_ip, uint16_t src_port, uint16_t dst_port,
              const void* payload, uint16_t payload_len) {
    static uint8_t udp_buf[1472];   /* 1500 - 20 (IP) - 8 (UDP) */
    udp_header_t* udph = (udp_header_t*)udp_buf;

    udph->src_port = htons(src_port);
    udph->dst_port = htons(dst_port);
    udph->length   = htons((uint16_t)(sizeof(udp_header_t) + payload_len));
    udph->checksum = 0;   /* Checksum disabled — allowed by RFC 768 */

    const uint8_t* pl = (const uint8_t*)payload;
    for (uint16_t i = 0; i < payload_len; i++)
        udp_buf[sizeof(udp_header_t) + i] = pl[i];

    ip_send(dst_ip, IP_PROTO_UDP, udp_buf,
            (uint16_t)(sizeof(udp_header_t) + payload_len));
}

/* ═══════════════════════════════════════════════════════════
 * IP RECEIVE DISPATCH
 * ═══════════════════════════════════════════════════════════ */

static void ip_receive(const uint8_t* data, uint16_t len) {
    if (len < (uint16_t)sizeof(ip_header_t)) return;
    const ip_header_t* iph = (const ip_header_t*)data;

    uint8_t ihl = (iph->ver_ihl & 0x0F) * 4;
    if ((iph->ver_ihl >> 4) != 4) return;  /* Not IPv4 */

    /* Check it's addressed to us (or broadcast) */
    if (iph->dst_ip != our_ip && iph->dst_ip != 0xFFFFFFFF) return;

    const uint8_t* payload = data + ihl;
    uint16_t payload_len   = (uint16_t)(ntohs(iph->tot_len) - ihl);

    /* Learn sender's IP→MAC mapping from their IP header */
    switch (iph->protocol) {
        case IP_PROTO_ICMP: icmp_receive(iph->src_ip, payload, payload_len); break;
        case IP_PROTO_UDP:  udp_receive(iph->src_ip,  payload, payload_len); break;
        default: break;
    }
}

/* ═══════════════════════════════════════════════════════════
 * MAIN RECEIVE ENTRY POINT
 * ═══════════════════════════════════════════════════════════ */

static void net_receive(const uint8_t* frame, uint16_t len) {
    if (len < (uint16_t)sizeof(eth_header_t)) return;

    const eth_header_t* eth = (const eth_header_t*)frame;
    const uint8_t* payload  = frame + sizeof(eth_header_t);
    uint16_t payload_len    = len - (uint16_t)sizeof(eth_header_t);

    switch (ntohs(eth->ethertype)) {
        case ETHERTYPE_ARP: arp_handle(payload, payload_len); break;
        case ETHERTYPE_IP:  ip_receive(payload, payload_len); break;
        default: break;
    }
}

/* ═══════════════════════════════════════════════════════════
 * NETWORK INIT
 * ═══════════════════════════════════════════════════════════ */

bool net_init(uint32_t ip, uint32_t gw, uint32_t mask) {
    our_ip  = ip;
    gateway = gw;
    netmask = mask;

    /* Zero ARP cache */
    for (int i = 0; i < ARP_CACHE_SIZE; i++) arp_cache[i].valid = false;
    for (int i = 0; i < UDP_MAX_LISTENERS; i++) udp_listeners[i].active = false;

    if (!rtl8139_init()) return false;

    our_mac = rtl8139_get_mac();
    rtl8139_set_rx_handler(net_receive);

    uint8_t* ip_b = (uint8_t*)&ip;
    vga_puts_color("  [NET] ", VGA_CYAN);
    vga_puts("IP: ");
    vga_put_int(ip_b[0]); vga_putchar('.');
    vga_put_int(ip_b[1]); vga_putchar('.');
    vga_put_int(ip_b[2]); vga_putchar('.');
    vga_put_int(ip_b[3]);
    vga_puts(" Mask: 255.255.255.0\n");

    return true;
}

/* ── net_get_ip: Get our IP ──────────────────────────────────── */
uint32_t net_get_ip(void) { return our_ip; }

/* ── net_ip_from_str: Parse "a.b.c.d" ───────────────────────── */
uint32_t net_ip_from_str(const char* s) {
    uint32_t ip = 0;
    for (int octet = 0; octet < 4; octet++) {
        uint32_t n = 0;
        while (*s >= '0' && *s <= '9') n = n * 10 + (uint32_t)(*s++ - '0');
        if (*s == '.') s++;
        ip |= (n & 0xFF) << (octet * 8);
    }
    return ip;
}

/* ── net_ip_to_str: Format IP to "a.b.c.d" ──────────────────── */
void net_ip_to_str(uint32_t ip, char* buf) {
    uint8_t* b = (uint8_t*)&ip;
    int pos = 0;
    for (int i = 0; i < 4; i++) {
        uint8_t v = b[i];
        if (v >= 100) { buf[pos++] = '0' + v/100; v %= 100; buf[pos++] = '0' + v/10; v %= 10; }
        else if (v >= 10) { buf[pos++] = '0' + v/10; v %= 10; }
        buf[pos++] = '0' + v;
        if (i < 3) buf[pos++] = '.';
    }
    buf[pos] = '\0';
}
