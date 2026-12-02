#ifndef __LCD_H
#define __LCD_H

#include "clock.h"

typedef struct {
  uint8_t temp_i;   /* 温度整数部分 */
  uint8_t temp_d;   /* 温度小数部分 */
  uint8_t hum_i;    /* 湿度整数部分 */
  uint8_t hum_d;    /* 湿度小数部分 */
  uint8_t sensor_ok;/* 1 = DHT11 正常 */
  uint8_t stale;    /* 1 = 超过 7s 没有新数据 */
  uint16_t up;      /* 上报帧数 */
  uint16_t dn;      /* 下行业务帧数 */
  uint16_t ack;     /* 应答帧数 */
} LcdEnv;

void LCD_Init(void);
uint16_t LCD_ReadID(void);
void LCD_Fill(uint16_t color);
void LCD_FillRect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color);
void LCD_ShowClock(const DateTime *dt, const LcdEnv *env);
void LCD_ShowSegTest(uint8_t phase, const uint8_t *raw);

#endif
