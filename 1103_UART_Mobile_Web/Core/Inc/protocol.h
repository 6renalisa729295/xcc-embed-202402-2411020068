#ifndef __PROTOCOL_H
#define __PROTOCOL_H

#include "clock.h"

typedef struct
{
  uint8_t probe;       /* host sent 0xFF boundary probe */
  uint8_t time_valid;  /* a valid 7-byte date/time frame arrived */
  uint8_t time_invalid;/* a frame arrived but failed checksum/range validation */
  DateTime time;
} ProtoEvent;

void PROTO_Init(void);
void PROTO_OnByte(uint8_t byte);
uint8_t PROTO_TakeEvent(ProtoEvent *ev);

#endif
