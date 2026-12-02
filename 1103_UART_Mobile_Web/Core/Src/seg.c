#include "seg.h"
#include "main.h"

/* 6 位七段数码管，挂接在 FSMC Bank1 NE3 (0x68000000)。
 * 硬件：FSMC_NE3 经反相器接两片 74HC573 的 LE，
 *       D[7:0]  -> 段选 a..g,dp
 *       D[13:8] -> 位选 DS1..DS6
 * 因此一次 16 位写就把「段码 + 位选」同时锁存。
 * 位选为高电平有效（实测：写 1<<(8+i) 可单独点亮第 i 位）。
 */
#define SEG_PORT   (*(volatile uint16_t *)0x68000000UL)

#define FSMC_BCR3  (*(volatile uint32_t *)0xA0000010UL)
#define FSMC_BTR3  (*(volatile uint32_t *)0xA0000014UL)

/* 逻辑段码：bit0..bit6 = a,b,c,d,e,f,g（1 = 点亮） */
static const uint8_t seg_code[10] = {
  0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F
};

static volatile uint8_t seg_buf[6];
static volatile uint8_t scan_idx;

/* 调试用：直接输出原始字节，绕过段码表和重映射，用于标定段位映射 */
static volatile uint8_t seg_raw[6];
static volatile uint8_t seg_raw_en;

/* 实测本板段选走线（D0..D7 -> 段）：
 *   D0=a  D1=b  D2=c  D3=d  D4=不接(小数点)  D5=f  D6=e  D7=g
 * 证据：写 0x3F（a..f）时显示的是「9」（a,b,c,d,f,g），说明 D4 那一路上没有段、
 * 而 0x80 点亮的是 g；写 0xEF 时整位全亮（7 段全中），据此定出 e 在 D6、f 在 D5。 */
static uint8_t SegRemap(uint8_t logical)
{
  uint8_t out = 0u;
  if (logical & 0x01u) out |= 0x01u;  /* a -> D0 */
  if (logical & 0x02u) out |= 0x02u;  /* b -> D1 */
  if (logical & 0x04u) out |= 0x04u;  /* c -> D2 */
  if (logical & 0x08u) out |= 0x08u;  /* d -> D3 */
  if (logical & 0x10u) out |= 0x40u;  /* e -> D6 */
  if (logical & 0x20u) out |= 0x20u;  /* f -> D5 */
  if (logical & 0x40u) out |= 0x80u;  /* g -> D7 */
  return out;
}

static uint16_t SegEncode(uint8_t digit)
{
  uint8_t code = seg_code[digit < 10u ? digit : 0u];
  return (uint16_t)SegRemap(code);
}

static uint16_t DigEncode(uint8_t pos)
{
  return (uint16_t)(1u << (8u + pos));
}

void SEG_Init(void)
{
  GPIO_InitTypeDef g = {0};

  __HAL_RCC_GPIOG_CLK_ENABLE();
  __HAL_RCC_FSMC_CLK_ENABLE();

  /* PG10 -> FSMC_NE3 (AF12) */
  g.Pin = GPIO_PIN_10;
  g.Mode = GPIO_MODE_AF_PP;
  g.Pull = GPIO_NOPULL;
  g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
  g.Alternate = GPIO_AF12_FSMC;
  HAL_GPIO_Init(GPIOG, &g);

  /* Bank1 NE3: SRAM 模式、16 位、写使能、Mode A 异步时序 */
  FSMC_BCR3 = 0u;
  FSMC_BCR3 = (1u << 0)     /* MBKEN                  */
            | (1u << 4)     /* MWID = 01 -> 16 bit    */
            | (1u << 12);   /* WREN                   */
  FSMC_BTR3 = (2u << 0)     /* ADDSET                 */
            | (12u << 8);   /* DATAST                 */

  for (uint8_t i = 0; i < 6u; i++) seg_buf[i] = 0u;
  scan_idx = 0u;
  SEG_Blank();
}

void SEG_Blank(void)
{
  SEG_PORT = 0x0000u;   /* 段全灭 + 位选全 0 */
}

void SEG_SetDigits(const uint8_t digits[6])
{
  seg_raw_en = 0u;
  for (uint8_t i = 0; i < 6u; i++) {
    seg_buf[i] = (uint8_t)(digits[i] < 10u ? digits[i] : 0u);
  }
}

void SEG_SetRawBytes(const uint8_t raw[6])
{
  for (uint8_t i = 0; i < 6u; i++) seg_raw[i] = raw[i];
  seg_raw_en = 1u;
}

/* 每 1ms 调用一次，轮流点亮一位 */
void SEG_Scan(void)
{
  uint8_t i = scan_idx;
  uint16_t seg = seg_raw_en ? (uint16_t)seg_raw[i] : (uint16_t)SegEncode(seg_buf[i]);
  SEG_PORT = (uint16_t)(seg | DigEncode(i));
  scan_idx = (uint8_t)((i + 1u) % 6u);
}
