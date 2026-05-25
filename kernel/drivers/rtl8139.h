#ifndef RTL8139_H
#define RTL8139_H
#include "../kernel.h"

typedef void (*rtl8139_rx_handler_t)(const uint8_t* data, uint16_t len);

bool           rtl8139_init(void);
bool           rtl8139_send(const void* data, uint16_t length);
const uint8_t* rtl8139_get_mac(void);
void           rtl8139_set_rx_handler(rtl8139_rx_handler_t handler);

#endif
