#ifndef __SEG_H
#define __SEG_H

#include <stdint.h>

void SEG_Init(void);
void SEG_SetDigits(const uint8_t digits[6]);
void SEG_SetRawBytes(const uint8_t raw[6]);
void SEG_Scan(void);
void SEG_Blank(void);

#endif
