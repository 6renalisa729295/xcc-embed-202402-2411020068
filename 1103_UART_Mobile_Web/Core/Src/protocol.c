#include "protocol.h"

/* Downlink: 0xFF probe, then 7 bytes [YY,MM,DD,hh,mm,ss,XOR].
 * YY is year-2000 (26 = 2026). The probe resynchronizes the byte boundary;
 * while a 7-byte frame is in progress 0xFF is treated as ordinary data. */
static uint8_t frame[7];
static uint8_t idx;
static volatile ProtoEvent event;

void PROTO_Init(void)
{
  idx = 0u;
  event.probe = 0u;
  event.time_valid = 0u;
  event.time_invalid = 0u;
}

static void ClearEvent(void)
{
  event.probe = 0u;
  event.time_valid = 0u;
  event.time_invalid = 0u;
}

void PROTO_OnByte(uint8_t byte)
{
  if (idx == 0u && byte == 0xFFu) {
    event.probe = 1u;
    return;
  }

  frame[idx++] = byte;
  if (idx < 7u) return;
  idx = 0u;

  uint8_t x = 0u;
  for (uint8_t i = 0; i < 6u; i++) x ^= frame[i];
  if (x != frame[6]) {
    event.time_invalid = 1u;
    return;
  }

  DateTime dt;
  dt.year = (uint16_t)(2000u + frame[0]);
  dt.mon  = frame[1];
  dt.day  = frame[2];
  dt.hour = frame[3];
  dt.min  = frame[4];
  dt.sec  = frame[5];
  if (Clock_Validate(&dt)) {
    event.time = dt;
    event.time_valid = 1u;
  } else {
    event.time_invalid = 1u;
  }
}

uint8_t PROTO_TakeEvent(ProtoEvent *ev)
{
  if (!ev) return 0u;
  if (!event.probe && !event.time_valid && !event.time_invalid) return 0u;
  *ev = event;
  ClearEvent();
  return 1u;
}
