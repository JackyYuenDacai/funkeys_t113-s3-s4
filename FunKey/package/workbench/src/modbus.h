#ifndef WB_MODBUS_H
#define WB_MODBUS_H

#include "wb.h"

uint16_t modbus_crc(const uint8_t *data, size_t len);
void modbus_enter(void);
void modbus_leave(void);
bool modbus_busy(void);
bool modbus_tick(uint32_t now_ms);
/* Return true only when leaving this tool. */
bool modbus_key(enum key key);
bool modbus_tap(int row);
void modbus_view(struct view *v);

#endif
