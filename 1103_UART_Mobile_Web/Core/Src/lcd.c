#include "lcd.h"
#include "main.h"
#include <string.h>
#include <stdio.h>

/* FSMC NE4, FSMC_A6 -> LCD RS。
 * 16 位模式下 HADDR[25:1] 接 FSMC_A[24:0]，因此 A6 对应地址位 7 (0x80)：
 *   0x6C000000 -> A6=0 -> RS=0 -> 命令
 *   0x6C000080 -> A6=1 -> RS=1 -> 数据
 */
#define LCD_COMMAND_REG (*(volatile uint16_t *)0x6C000000UL)
#define LCD_DATA_REG    (*(volatile uint16_t *)0x6C000080UL)

/* 本板 2.8" 屏是横装的 320x240 玻璃（可视区宽>高），
 * 必须用 MV（行列交换）模式，否则 240x320 的地址空间会越界、
 * 画面整体旋转 90° 并且错位。 */
#define LCD_W 320u
#define LCD_H 240u

/* MADCTL 取值（改一个字节即可翻转画面，无需重排布局）：
 *   0x28 = MV|BGR            -> 横屏（实测左右镜像）
 *   0x68 = MX|MV|BGR         -> 横屏，正常方向  <== 当前
 *   0xA8 = MY|MV|BGR         -> 横屏，上下翻转
 *   0xE8 = MY|MX|MV|BGR      -> 横屏，旋转 180°
 */
#define LCD_MADCTL 0x68u

/* 配色 */
#define C_WHITE 0xFFFFu
#define C_NAVY  0x0010u
#define C_BLUE  0x001Fu
#define C_GREEN 0x07E0u
#define C_RED   0xF800u
#define C_MAG   0xF81Fu

static void LCD_WR_REG(uint16_t cmd) { LCD_COMMAND_REG = cmd; }
static void LCD_WR_DATA(uint16_t data) { LCD_DATA_REG = data; }
static uint16_t LCD_RD_DATA(void) { return LCD_DATA_REG; }

/* 读控制器 ID：正常应返回 0x9341 */
uint16_t LCD_ReadID(void)
{
  uint16_t hi, lo;
  LCD_WR_REG(0x00D3u);
  (void)LCD_RD_DATA();          /* dummy */
  (void)LCD_RD_DATA();          /* 版本号，通常 0x00 */
  hi = (uint16_t)(LCD_RD_DATA() & 0x00FFu);
  lo = (uint16_t)(LCD_RD_DATA() & 0x00FFu);
  return (uint16_t)((hi << 8) | lo);
}

static void LCD_Window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
  LCD_WR_REG(0x2Au);
  LCD_WR_DATA(x0 >> 8); LCD_WR_DATA(x0 & 0xFFu);
  LCD_WR_DATA(x1 >> 8); LCD_WR_DATA(x1 & 0xFFu);
  LCD_WR_REG(0x2Bu);
  LCD_WR_DATA(y0 >> 8); LCD_WR_DATA(y0 & 0xFFu);
  LCD_WR_DATA(y1 >> 8); LCD_WR_DATA(y1 & 0xFFu);
  LCD_WR_REG(0x2Cu);
}

typedef struct { uint8_t cmd; uint8_t len; const uint8_t *par; } LcdCmd;

static const uint8_t p_cf[]  = {0x00,0xC1,0x30};
static const uint8_t p_ed[]  = {0x64,0x03,0x12,0x81};
static const uint8_t p_e8[]  = {0x85,0x10,0x7A};
static const uint8_t p_cb[]  = {0x39,0x2C,0x00,0x34,0x02};
static const uint8_t p_f7[]  = {0x20};
static const uint8_t p_ea[]  = {0x00,0x00};
static const uint8_t p_c0[]  = {0x1B};
static const uint8_t p_c1[]  = {0x01};
static const uint8_t p_c5[]  = {0x30,0x30};
static const uint8_t p_c7[]  = {0xB7};
static const uint8_t p_36[]  = {LCD_MADCTL};
static const uint8_t p_3a[]  = {0x55}; /* RGB565 */
static const uint8_t p_b1[]  = {0x00,0x1A};
static const uint8_t p_b6[]  = {0x0A,0xA2};
static const uint8_t p_f2[]  = {0x00};
static const uint8_t p_26[]  = {0x01};
static const uint8_t p_e0[]  = {0x0F,0x2A,0x28,0x08,0x0E,0x08,0x54,0xA9,0x43,0x0A,0x0F,0x00,0x00,0x00,0x00};
static const uint8_t p_e1[]  = {0x00,0x15,0x17,0x07,0x11,0x06,0x2B,0x56,0x3C,0x05,0x10,0x0F,0x3F,0x3F,0x0F};

static const LcdCmd init_seq[] = {
  {0xCF,3,p_cf},{0xED,4,p_ed},{0xE8,3,p_e8},{0xCB,5,p_cb},
  {0xF7,1,p_f7},{0xEA,2,p_ea},{0xC0,1,p_c0},{0xC1,1,p_c1},
  {0xC5,2,p_c5},{0xC7,1,p_c7},{0x36,1,p_36},{0x3A,1,p_3a},
  {0xB1,2,p_b1},{0xB6,2,p_b6},{0xF2,1,p_f2},{0x26,1,p_26},
  {0xE0,15,p_e0},{0xE1,15,p_e1}
};

void LCD_Init(void)
{
  HAL_Delay(50);
  LCD_WR_REG(0x0001u);          /* 软件复位 */
  HAL_Delay(120);
  for (unsigned i = 0; i < sizeof(init_seq)/sizeof(init_seq[0]); i++) {
    LCD_WR_REG(init_seq[i].cmd);
    for (uint8_t k = 0; k < init_seq[i].len; k++) LCD_WR_DATA(init_seq[i].par[k]);
  }
  LCD_WR_REG(0x11u);
  HAL_Delay(120);
  LCD_WR_REG(0x29u);
  LCD_Fill(0x0000u);
}

void LCD_Fill(uint16_t color)
{
  LCD_Window(0, 0, LCD_W - 1u, LCD_H - 1u);
  for (uint32_t i = 0; i < (uint32_t)LCD_W * LCD_H; i++) LCD_WR_DATA(color);
}

void LCD_FillRect(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t color)
{
  if (x0 > x1 || y0 > y1) return;
  if (x1 >= LCD_W) x1 = LCD_W - 1u;
  if (y1 >= LCD_H) y1 = LCD_H - 1u;
  LCD_Window(x0, y0, x1, y1);
  for (uint32_t i = 0; i < ((uint32_t)(x1 - x0 + 1u) * (uint32_t)(y1 - y0 + 1u)); i++) LCD_WR_DATA(color);
}

/* 5x7 字模：每个字符 5 列，每列 1 字节，bit0 = 最上面一行、bit6 = 最下面一行。 */
typedef struct { char ch; uint8_t c[5]; } Glyph;

static const Glyph font[] = {
  {' ', {0x00,0x00,0x00,0x00,0x00}},
  {'0', {0x3E,0x51,0x49,0x45,0x3E}},
  {'1', {0x00,0x42,0x7F,0x40,0x00}},
  {'2', {0x42,0x61,0x51,0x49,0x46}},
  {'3', {0x21,0x41,0x45,0x4B,0x31}},
  {'4', {0x18,0x14,0x12,0x7F,0x10}},
  {'5', {0x27,0x45,0x45,0x45,0x39}},
  {'6', {0x3C,0x4A,0x49,0x49,0x30}},
  {'7', {0x01,0x71,0x09,0x05,0x03}},
  {'8', {0x36,0x49,0x49,0x49,0x36}},
  {'9', {0x06,0x49,0x49,0x29,0x1E}},
  {'-', {0x08,0x08,0x08,0x08,0x08}},
  {':', {0x00,0x36,0x36,0x00,0x00}},
  {'.', {0x00,0x60,0x60,0x00,0x00}},
  {',', {0x00,0x40,0x20,0x00,0x00}},
  {'/', {0x20,0x10,0x08,0x04,0x02}},
  {'%', {0x23,0x13,0x08,0x64,0x62}},
  {'!', {0x00,0x00,0x5F,0x00,0x00}},
  {'_', {0x40,0x40,0x40,0x40,0x40}},
  {'>', {0x41,0x22,0x14,0x08,0x00}},
  {'<', {0x08,0x14,0x22,0x41,0x00}},
  {'+', {0x08,0x08,0x3E,0x08,0x08}},
  {'A', {0x7E,0x11,0x11,0x11,0x7E}},
  {'B', {0x7F,0x49,0x49,0x49,0x36}},
  {'C', {0x3E,0x41,0x41,0x41,0x22}},
  {'D', {0x7F,0x41,0x41,0x22,0x1C}},
  {'E', {0x7F,0x49,0x49,0x49,0x41}},
  {'F', {0x7F,0x09,0x09,0x09,0x01}},
  {'G', {0x3E,0x41,0x49,0x49,0x7A}},
  {'H', {0x7F,0x08,0x08,0x08,0x7F}},
  {'I', {0x00,0x41,0x7F,0x41,0x00}},
  {'J', {0x20,0x40,0x41,0x3F,0x01}},
  {'K', {0x7F,0x08,0x14,0x22,0x41}},
  {'L', {0x7F,0x40,0x40,0x40,0x40}},
  {'M', {0x7F,0x02,0x0C,0x02,0x7F}},
  {'N', {0x7F,0x04,0x08,0x10,0x7F}},
  {'O', {0x3E,0x41,0x41,0x41,0x3E}},
  {'P', {0x7F,0x09,0x09,0x09,0x06}},
  {'Q', {0x3E,0x41,0x51,0x21,0x5E}},
  {'R', {0x7F,0x09,0x19,0x29,0x46}},
  {'S', {0x46,0x49,0x49,0x49,0x31}},
  {'T', {0x01,0x01,0x7F,0x01,0x01}},
  {'U', {0x3F,0x40,0x40,0x40,0x3F}},
  {'V', {0x1F,0x20,0x40,0x20,0x1F}},
  {'W', {0x3F,0x40,0x38,0x40,0x3F}},
  {'X', {0x63,0x14,0x08,0x14,0x63}},
  {'Y', {0x07,0x08,0x70,0x08,0x07}},
  {'Z', {0x61,0x51,0x49,0x45,0x43}},
};

static const uint8_t *FontCols(char ch)
{
  if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
  for (unsigned i = 0; i < sizeof(font)/sizeof(font[0]); i++) {
    if (font[i].ch == ch) return font[i].c;
  }
  return font[0].c;
}

/* scale 倍放大，字符占 5*scale 宽、7*scale 高。字间距 1*scale。
 * 注意：LCD 的显存窗口是「按行」自增的（先从左到右扫一行，再换下一行），
 * 所以必须一行一行地送像素；按列送会把字形转置，整屏变成竖条。 */
static void LCD_DrawChar(uint16_t x, uint16_t y, char ch, uint16_t fg, uint16_t bg, uint8_t scale)
{
  const uint8_t *cols = FontCols(ch);
  uint16_t w = (uint16_t)(5u * scale);
  uint16_t h = (uint16_t)(7u * scale);
  if (scale == 0u) return;
  if ((uint32_t)x + w > LCD_W || (uint32_t)y + h > LCD_H) return;
  LCD_Window(x, y, (uint16_t)(x + w - 1u), (uint16_t)(y + h - 1u));
  for (uint8_t row = 0; row < 7u; row++) {
    for (uint8_t ry = 0; ry < scale; ry++) {
      for (uint8_t cx = 0; cx < 5u; cx++) {
        uint16_t color = (cols[cx] & (1u << row)) ? fg : bg;
        for (uint8_t rx = 0; rx < scale; rx++) LCD_WR_DATA(color);
      }
    }
  }
}

/* 从 (x,y) 起左对齐绘制一段文字，返回结束 x 坐标 */
static uint16_t LCD_DrawText(uint16_t x, uint16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
  while (*s) {
    LCD_DrawChar(x, y, *s++, fg, bg, scale);
    x = (uint16_t)(x + 6u * scale);
  }
  return x;
}

/* 水平居中绘制一行文字 */
static void LCD_DrawCentered(uint16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale)
{
  uint16_t n = (uint16_t)strlen(s);
  uint16_t w = (uint16_t)(n * 6u * scale);
  uint16_t x = (w < LCD_W) ? (uint16_t)((LCD_W - w) / 2u) : 0u;
  (void)LCD_DrawText(x, y, s, fg, bg, scale);
}

/* Sakamoto 算法：0=周日 */
static uint8_t Dow(uint16_t y, uint8_t m, uint8_t d)
{
  static const uint8_t t[] = {0,3,2,5,0,3,5,1,4,6,2,4};
  uint32_t yy = y;
  if (m < 3u) yy -= 1u;
  uint32_t idx = (m >= 1u && m <= 12u) ? m - 1u : 0u;
  uint32_t v = (yy + yy/4u - yy/100u + yy/400u + t[idx] + d) % 7u;
  return (uint8_t)v;
}

static const char *const wday_name[7] = {"SUN","MON","TUE","WED","THU","FRI","SAT"};

void LCD_ShowClock(const DateTime *dt, const LcdEnv *env)
{
  char line[32];
  char date[16];

  LCD_Fill(C_WHITE);
  LCD_FillRect(0, 118u, LCD_W - 1u, LCD_H - 1u, C_BLUE);

  /* 标题 */
  LCD_DrawCentered(16u, "DHT11 NET GATEWAY", C_NAVY, C_WHITE, 2u);

  /* 时间：绿色底框 + 红色大字（8 字符 x 6 x 3 = 144 宽，21 高） */
  LCD_FillRect(76u, 44u, 243u, 92u, C_GREEN);
  snprintf(line, sizeof(line), "%02u:%02u:%02u",
           (unsigned)dt->hour, (unsigned)dt->min, (unsigned)dt->sec);
  LCD_DrawText(86u, 56u, line, C_RED, C_GREEN, 3u);

  /* 日期 + 星期 */
  snprintf(date, sizeof(date), "%04u-%02u-%02u",
           (unsigned)dt->year, (unsigned)dt->mon, (unsigned)dt->day);
  {
    const char *wd = wday_name[Dow(dt->year, dt->mon, dt->day) % 7u];
    uint16_t total = (uint16_t)((strlen(date) + 1u + strlen(wd)) * 6u * 2u);
    uint16_t x = (uint16_t)((LCD_W - total) / 2u);
    x = LCD_DrawText(x, 100u, date, C_NAVY, C_WHITE, 2u);
    x = LCD_DrawText(x, 100u, " ", C_NAVY, C_WHITE, 2u);
    (void)LCD_DrawText(x, 100u, wd, C_MAG, C_WHITE, 2u);
  }

  /* 温湿度 */
  snprintf(line, sizeof(line), "TEMP: %u.%u C",
           (unsigned)(env ? env->temp_i : 0u), (unsigned)(env ? env->temp_d : 0u));
  LCD_DrawText(12u, 126u, line, C_WHITE, C_BLUE, 3u);

  snprintf(line, sizeof(line), "HUMI: %u.%u %%RH",
           (unsigned)(env ? env->hum_i : 0u), (unsigned)(env ? env->hum_d : 0u));
  LCD_DrawText(12u, 158u, line, C_WHITE, C_BLUE, 3u);

  /* 收发统计 */
  const char *st = "OK";
  if (env && env->stale) st = "STALE";
  else if (env && !env->sensor_ok) st = "ERR";
  snprintf(line, sizeof(line), "UP %u DN %u A %u %s",
           (unsigned)(env ? env->up : 0u), (unsigned)(env ? env->dn : 0u),
           (unsigned)(env ? env->ack : 0u), st);
  LCD_DrawText(12u, 192u, line, C_WHITE, C_BLUE, 2u);

  snprintf(line, sizeof(line), "DHT11: %s", (env && env->sensor_ok) ? "OK" : "ERR");
  LCD_DrawText(12u, 214u, line, (env && env->sensor_ok) ? C_GREEN : C_RED, C_BLUE, 2u);
}

/* 数码管段码标定画面：把六位要输出的原始字节直接显示在屏上，
 * 方便对照数码管实际亮起的段位反推硬件映射。 */
void LCD_ShowSegTest(uint8_t phase, const uint8_t *raw)
{
  static const char hex[] = "0123456789ABCDEF";
  char title[16];
  char line[32];

  LCD_Fill(0x0000u);

  snprintf(title, sizeof(title), "SEG TEST %c", phase ? 'B' : 'A');
  LCD_FillRect(0u, 0u, LCD_W - 1u, 46u, C_BLUE);
  LCD_DrawCentered(12u, title, C_WHITE, C_BLUE, 3u);

  LCD_DrawCentered(70u, "RAW BYTES D1..D6", C_WHITE, 0x0000u, 2u);

  int p = 0;
  for (uint8_t i = 0; i < 6u; i++) {
    if (i) line[p++] = ' ';
    line[p++] = hex[(raw[i] >> 4) & 0x0Fu];
    line[p++] = hex[raw[i] & 0x0Fu];
  }
  line[p] = '\0';
  LCD_DrawCentered(110u, line, C_GREEN, 0x0000u, 3u);

  LCD_DrawCentered(176u, "PRESS K0 TO EXIT", C_MAG, 0x0000u, 2u);
  LCD_DrawCentered(214u, "SET BY PC WEB PAGE", C_WHITE, 0x0000u, 1u);
}
