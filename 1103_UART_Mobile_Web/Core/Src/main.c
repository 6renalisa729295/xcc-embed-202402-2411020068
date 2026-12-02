/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Experiment 7 firmware: DHT11 + clock + USART1 text protocol
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"
#include "dht11.h"
#include "fsmc.h"
#include "lcd.h"
#include "clock.h"
#include "seg.h"
#include "protocol.h"

#include <stdio.h>
#include <string.h>

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);

/* USER CODE BEGIN PFP */
static void UART_Send(const char *s);
static void Key_Task_1ms(void);
static void Build_Seg_Digits(const DateTime *dt, uint8_t digits[6]);
/* USER CODE END PFP */

/* USER CODE BEGIN PV */
static uint8_t uart_rx_byte;
static uint8_t key_state[3];
static uint8_t key_cnt[3];
static uint8_t key_mode; /* 0=hour, 1=minute, 2=day */
static uint32_t last_valid_tick;
static uint32_t last_err_tick;
static uint32_t last_lcd_tick;
static uint8_t temp_value;
static uint8_t hum_value;
static uint8_t temp_dec;
static uint8_t hum_dec;
static uint8_t err_flag;
static uint16_t cnt_up;    /* 上报帧数 */
static uint16_t cnt_dn;    /* 下行业务帧数 */
static uint16_t cnt_ack;   /* 应答帧数 */

/* 数码管段码标定模式：上电先跑，按 K0 退出进入正常显示 */
static uint8_t segtest_active;
static uint8_t segtest_phase;
static uint32_t segtest_tick;
static uint32_t segtest_boot;
static uint32_t ping_tick;

/* 标定用的两组原始字节：A 组是 bit0..bit5 的单位模式，
 * B 组覆盖 bit6/bit7 和全亮/全灭/间隔，用来确定剩余映射。 */
static const uint8_t seg_pat_a[6] = {0x01u, 0x02u, 0x04u, 0x08u, 0x10u, 0x20u};
static const uint8_t seg_pat_b[6] = {0x40u, 0x80u, 0x3Fu, 0x00u, 0x7Fu, 0x55u};
/* USER CODE END PV */

/* USER CODE BEGIN 0 */
static void UART_Send(const char *s)
{
  if (s && *s) (void)HAL_UART_Transmit(&huart1, (uint8_t *)s, (uint16_t)strlen(s), 200u);
}

static void Build_Seg_Digits(const DateTime *dt, uint8_t digits[6])
{
  digits[0] = (uint8_t)(dt->hour / 10u);
  digits[1] = (uint8_t)(dt->hour % 10u);
  digits[2] = (uint8_t)(dt->min / 10u);
  digits[3] = (uint8_t)(dt->min % 10u);
  digits[4] = (uint8_t)(dt->sec / 10u);
  digits[5] = (uint8_t)(dt->sec % 10u);
}

static void Key_Task_1ms(void)
{
  static const uint16_t pins[3] = {GPIO_PIN_1, GPIO_PIN_2, GPIO_PIN_3};
  for (uint8_t i = 0; i < 3u; i++) {
    uint8_t raw = (HAL_GPIO_ReadPin(GPIOE, pins[i]) == GPIO_PIN_RESET) ? 1u : 0u;
    if (raw != key_state[i]) {
      if (++key_cnt[i] >= 20u) {
        key_state[i] = raw;
        key_cnt[i] = 0u;
        if (raw) {
          DateTime dt;
          Clock_Get(&dt);
          if (i == 0u) {
            key_mode = (uint8_t)((key_mode + 1u) % 3u);
          } else if (i == 1u) {
            int8_t delta = 1;
            if (key_mode == 0u) dt.hour = (uint8_t)((dt.hour + delta + 24u) % 24u);
            else if (key_mode == 1u) dt.min = (uint8_t)((dt.min + delta + 60u) % 60u);
            else dt.day = (uint8_t)(dt.day >= Clock_DaysInMonth(dt.year, dt.mon) ? 1u : dt.day + 1u);
            (void)Clock_Set(&dt);
          } else {
            if (key_mode == 0u) dt.hour = (uint8_t)((dt.hour + 23u) % 24u);
            else if (key_mode == 1u) dt.min = (uint8_t)((dt.min + 59u) % 60u);
            else dt.day = (uint8_t)(dt.day <= 1u ? Clock_DaysInMonth(dt.year, dt.mon) : dt.day - 1u);
            (void)Clock_Set(&dt);
          }
        }
      }
    } else {
      key_cnt[i] = 0u;
    }
  }
}
/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{
  /* MCU Configuration--------------------------------------------------------*/
  HAL_Init();
  SystemClock_Config();

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_TIM6_Init();
  MX_TIM7_Init();
  MX_USART1_UART_Init();
  MX_FSMC_Init();

  /* USER CODE BEGIN 2 */
  Clock_Init();
  PROTO_Init();
  SEG_Init();
  LCD_Init();
  {
    uint16_t lcd_id = LCD_ReadID();
    char idmsg[32];
    snprintf(idmsg, sizeof(idmsg), "LCD,ID,0x%04X\r\n", (unsigned)lcd_id);
    UART_Send(idmsg);
  }
  DHT11_Init();

  (void)HAL_TIM_Base_Start_IT(&htim6);
  (void)HAL_TIM_Base_Start_IT(&htim7);
  (void)HAL_UART_Receive_IT(&huart1, &uart_rx_byte, 1u);

  last_valid_tick = HAL_GetTick();
  last_err_tick = last_valid_tick;
  last_lcd_tick = last_valid_tick;

  /* 段码标定模式：默认关闭；把下面改成 1u 可在上电时进入数码管标定画面 */
  segtest_active = 0u;
  segtest_phase = 0u;
  segtest_boot = HAL_GetTick();
  segtest_tick = segtest_boot;

  UART_Send("ACK,BOOT\r\n");
  /* USER CODE END 2 */

  /* Infinite loop */
  while (1)
  {
    /* USER CODE BEGIN 3 */
    ProtoEvent ev;
    if (PROTO_TakeEvent(&ev)) {
      if (ev.probe) { UART_Send("ACK,P\r\n"); cnt_ack++; }
      if (ev.time_valid) {
        cnt_dn++;
        if (Clock_Set(&ev.time)) { UART_Send("ACK,T\r\n"); cnt_ack++; }
        else UART_Send("ERR,INVALID\r\n");
        DateTime dt; Clock_Get(&dt);
        char msg[64];
        snprintf(msg, sizeof(msg), "TIME,%04u,%02u,%02u,%02u,%02u,%02u\r\n",
                 (unsigned)dt.year, (unsigned)dt.mon, (unsigned)dt.day,
                 (unsigned)dt.hour, (unsigned)dt.min, (unsigned)dt.sec);
        UART_Send(msg);
      }
      if (ev.time_invalid) UART_Send("ERR,INVALID\r\n");
    }

    /* ---- 数码管段码标定模式（上电先跑，按 K0 退出） ---- */
    if (segtest_active) {
      uint32_t tnow = HAL_GetTick();
      const uint8_t *pat = segtest_phase ? seg_pat_b : seg_pat_a;

      if ((tnow - segtest_tick) > 5000u) {
        segtest_tick = tnow;
        segtest_phase = (uint8_t)(segtest_phase ^ 1u);
        pat = segtest_phase ? seg_pat_b : seg_pat_a;
        LCD_ShowSegTest(segtest_phase, pat);
      }
      SEG_SetRawBytes(pat);

      if ((tnow - ping_tick) >= 2000u) {
        ping_tick = tnow;
        UART_Send("PING\r\n");
      }

      if (((tnow - segtest_boot) > 1000u &&
           HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_1) == GPIO_PIN_RESET) ||
          ((tnow - segtest_boot) > 120000u)) {
        segtest_active = 0u;
        last_lcd_tick = 0u;
        LCD_Fill(0x0000u);
      }
      continue;
    }

    DateTime dt;
    Clock_Get(&dt);
    uint8_t digits[6];
    Build_Seg_Digits(&dt, digits);
    SEG_SetDigits(digits);

    if (dht11.valid) {
      temp_value = dht11.raw[2];
      hum_value = dht11.raw[0];
      temp_dec = dht11.raw[3];
      hum_dec = dht11.raw[1];
      dht11.valid = 0u;
      err_flag = 0u;
      last_valid_tick = HAL_GetTick();
      char msg[96];
      snprintf(msg, sizeof(msg), "ENV,%04u,%02u,%02u,%02u,%02u,%02u,%u,%u\r\n",
               (unsigned)dt.year, (unsigned)dt.mon, (unsigned)dt.day,
               (unsigned)dt.hour, (unsigned)dt.min, (unsigned)dt.sec,
               (unsigned)temp_value, (unsigned)hum_value);
      UART_Send(msg);
      cnt_up++;
    }

    uint32_t now = HAL_GetTick();
    if (dht11.status != 0u && !err_flag && (now - last_err_tick) > 5000u) {
      err_flag = 1u;
      last_err_tick = now;
      char msg[48];
      snprintf(msg, sizeof(msg), "ERR,DHT,%u\r\n", (unsigned)dht11.status);
      UART_Send(msg);
    }

    if ((now - last_lcd_tick) > 500u) {
      last_lcd_tick = now;
      LcdEnv env;
      env.temp_i = temp_value;
      env.temp_d = temp_dec;
      env.hum_i = hum_value;
      env.hum_d = hum_dec;
      env.sensor_ok = (uint8_t)((err_flag == 0u) && (dht11.status == 0u));
      env.stale = (uint8_t)((now - last_valid_tick) > 7000u);
      env.up = cnt_up;
      env.dn = cnt_dn;
      env.ack = cnt_ack;
      LCD_ShowClock(&dt, &env);
    }
    /* USER CODE END 3 */
  }
}

/**
  * @brief System Clock Configuration
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 4;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6) {
    DHT11_Task();
  } else if (htim->Instance == TIM7) {
    Clock_Tick1ms();
    Key_Task_1ms();
    SEG_Scan();
  }
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
  if (huart->Instance == USART1) {
    PROTO_OnByte(uart_rx_byte);
    (void)HAL_UART_Receive_IT(&huart1, &uart_rx_byte, 1u);
  }
}
/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  */
void Error_Handler(void)
{
  __disable_irq();
  while (1)
  {
  }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
}
#endif /* USE_FULL_ASSERT */
