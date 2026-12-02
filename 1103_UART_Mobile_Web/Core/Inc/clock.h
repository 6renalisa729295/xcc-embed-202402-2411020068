#ifndef __CLOCK_H
#define __CLOCK_H

#include <stdint.h>

typedef struct
{
  uint16_t year;
  uint8_t mon;
  uint8_t day;
  uint8_t hour;
  uint8_t min;
  uint8_t sec;
} DateTime;

void Clock_Init(void);
void Clock_Tick1ms(void);
uint8_t Clock_Set(const DateTime *dt);
void Clock_Get(DateTime *dt);
uint32_t Clock_UptimeSec(void);
uint8_t Clock_IsLeap(uint16_t year);
uint8_t Clock_DaysInMonth(uint16_t year, uint8_t mon);
uint8_t Clock_Validate(const DateTime *dt);

#endif
