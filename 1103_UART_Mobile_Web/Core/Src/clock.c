#include "clock.h"

static volatile DateTime now;
static volatile uint16_t ms_count;
static volatile uint32_t uptime_sec;

static const uint8_t dim[12] = {31,28,31,30,31,30,31,31,30,31,30,31};

uint8_t Clock_IsLeap(uint16_t year)
{
  return ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) ? 1u : 0u;
}

uint8_t Clock_DaysInMonth(uint16_t year, uint8_t mon)
{
  if (mon < 1u || mon > 12u) return 0u;
  if (mon == 2u && Clock_IsLeap(year)) return 29u;
  return dim[mon - 1u];
}

uint8_t Clock_Validate(const DateTime *dt)
{
  if (dt == 0) return 0u;
  if (dt->year < 2000u || dt->year > 2099u) return 0u;
  if (dt->mon < 1u || dt->mon > 12u) return 0u;
  if (dt->day < 1u || dt->day > Clock_DaysInMonth(dt->year, dt->mon)) return 0u;
  if (dt->hour > 23u || dt->min > 59u || dt->sec > 59u) return 0u;
  return 1u;
}

void Clock_Init(void)
{
  now.year = 2026u;
  now.mon = 1u;
  now.day = 1u;
  now.hour = 0u;
  now.min = 0u;
  now.sec = 0u;
  ms_count = 0u;
  uptime_sec = 0u;
}

uint8_t Clock_Set(const DateTime *dt)
{
  if (!Clock_Validate(dt)) return 0u;
  now = *dt;
  ms_count = 0u;
  return 1u;
}

void Clock_Get(DateTime *dt)
{
  if (dt) *dt = now;
}

uint32_t Clock_UptimeSec(void)
{
  return uptime_sec;
}

void Clock_Tick1ms(void)
{
  if (++ms_count < 1000u) return;
  ms_count = 0u;
  uptime_sec++;

  if (++now.sec < 60u) return;
  now.sec = 0u;
  if (++now.min < 60u) return;
  now.min = 0u;
  if (++now.hour < 24u) return;
  now.hour = 0u;
  if (++now.day <= Clock_DaysInMonth(now.year, now.mon)) return;
  now.day = 1u;
  if (++now.mon <= 12u) return;
  now.mon = 1u;
  now.year++;
  if (now.year > 2099u) now.year = 2000u;
}
