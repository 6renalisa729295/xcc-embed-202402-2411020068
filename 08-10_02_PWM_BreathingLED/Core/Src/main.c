/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "tim.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */
typedef enum
{
  KEY_IDLE = 0,
  KEY_DEBOUNCE_PRESS,   /* 已捕获下降沿，等待 20 ms 稳定低电平 */
  KEY_HELD,             /* 已确认按下，等待释放 */
  KEY_DEBOUNCE_RELEASE  /* 已检测到高电平，等待 20 ms 稳定释放 */
} key_state_t;
/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* ================= 实验参数 =================
 * TIM6 : 84 MHz / (83+1) / (999+1) = 1 kHz  -> 1 ms 应用节拍
 * TIM10: 168 MHz / (20+1) / (799+1) = 10 kHz -> PWM 周期 100 us
 * 有效低电平占空比 = CCR1 / (ARR+1) = CCR1 / 800
 */
#define MODE_NORMAL         0u   /* 常亮：CCR1 = 800 */
#define MODE_BLINK          1u   /* 闪烁：每 500 ms 翻转，完整周期约 1 s */
#define MODE_BREATH         2u   /* 呼吸：0->800->0 */

#define PWM_MAX             800u /* ARR + 1，CCR1 上限 */
#define PWM_MIN             0u
#define BLINK_HALF_MS       500u /* 闪烁半周期 */
#define BREATH_STEP         4    /* 每次更新变化 4 个计数 */

/* 呼吸完整周期 = 2 * (800/4) * BREATH_INTERVAL_MS
 * 基础 2 s 版本：5 ms 更新（0->800 用 200 次，来回共 400 次 = 2000 ms）
 * 4 s 验证版本：只把下面一行改成 10u（PWM 频率和 CCR1 范围均不变）
 */
#define BREATH_INTERVAL_MS  5u

#define KEY_DEBOUNCE_MS     20u  /* 连续 20 ms 稳定电平确认一次按下/释放 */

/* 任务1 固定占空比测试：置 1 后停用灯效逻辑，
 * 每 3 s 依次输出 CCR1 = 0 / 200 / 400 / 800，观察完改回 0 恢复综合程序。
 */
#define FIXED_DUTY_TEST     0
#define FIXED_DUTY_STEP_MS  3000u
/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */
volatile uint32_t g_tick_ms = 0;   /* TIM6 每 1 ms 加 1 */
volatile uint8_t  g_key_edge = 0;  /* EXTI 只记录“出现下降沿”这一候选事件 */

static uint8_t  g_mode = MODE_NORMAL;
static uint16_t g_ccr = PWM_MAX;
static int8_t   g_breath_dir = 1;      /* +1 变亮，-1 变暗 */
static uint32_t g_last_blink_ms = 0;
static uint32_t g_last_breath_ms = 0;

#if !FIXED_DUTY_TEST
static key_state_t g_key_state = KEY_IDLE;
static uint32_t    g_key_time_ms = 0;
#endif

#if FIXED_DUTY_TEST
static const uint16_t g_fixed_ccr[4] = {0u, 200u, 400u, 800u};
static uint8_t  g_fixed_index = 0;
static uint32_t g_fixed_time_ms = 0;
#endif
/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */
static void pwm_set(uint16_t ccr);
static void led_mode_enter(uint8_t mode, uint32_t now_ms);
static void key_scan(uint32_t now_ms);
static void effect_update(uint32_t now_ms);
/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* 写 TIM10_CH1 的比较值；CCR1 越大，PF6 低电平时间越长，LED 越亮 */
static void pwm_set(uint16_t ccr)
{
  __HAL_TIM_SET_COMPARE(&htim10, TIM_CHANNEL_1, ccr);
}

/* 进入某一模式时重置亮度、方向和计时基准，保证效果可重复 */
static void led_mode_enter(uint8_t mode, uint32_t now_ms)
{
  g_mode = mode;

  switch (mode)
  {
    case MODE_BLINK:
      g_ccr = PWM_MAX;                 /* 先从“亮”开始，500 ms 后转暗 */
      g_last_blink_ms = now_ms;
      break;

    case MODE_BREATH:
      g_ccr = PWM_MIN;                 /* 从熄灭开始逐渐变亮 */
      g_breath_dir = 1;
      g_last_breath_ms = now_ms;
      break;

    case MODE_NORMAL:
    default:
      g_mode = MODE_NORMAL;
      g_ccr = PWM_MAX;
      break;
  }

  pwm_set(g_ccr);
}

/* 按键状态机：主循环以 1 ms 节拍调用，完成消抖和模式切换
 * - 只把 EXTI 捕获到的下降沿当作“候选事件”
 * - 连续 20 ms 低电平才确认按下，并只切换一次
 * - 连续 20 ms 高电平才确认释放，之后才允许下一次按下
 */
static void key_scan(uint32_t now_ms)
{
#if FIXED_DUTY_TEST
  /* 任务1 测试期间停用按键切换，避免 CCR1 被模式逻辑覆盖 */
  (void)now_ms;
#else
  uint8_t edge;
  GPIO_PinState pin;

  /* 短临界区取走并清零事件标志，避免与 EXTI 读写交错丢失事件 */
  __disable_irq();
  edge = g_key_edge;
  g_key_edge = 0u;
  __enable_irq();

  pin = HAL_GPIO_ReadPin(GPIOE, GPIO_PIN_0);

  switch (g_key_state)
  {
    case KEY_IDLE:
      if (edge)
      {
        g_key_time_ms = now_ms;
        g_key_state = KEY_DEBOUNCE_PRESS;
      }
      break;

    case KEY_DEBOUNCE_PRESS:
      if (pin == GPIO_PIN_SET)         /* 抖动或脉冲干扰，未达到 20 ms */
      {
        g_key_state = KEY_IDLE;
      }
      else if ((uint32_t)(now_ms - g_key_time_ms) >= KEY_DEBOUNCE_MS)
      {
        /* 有效按下：切换 常亮 -> 闪烁 -> 呼吸 -> 常亮 */
        g_mode = (uint8_t)((g_mode + 1u) % 3u);
        led_mode_enter(g_mode, now_ms);
        g_key_state = KEY_HELD;        /* 按住期间不再重复切换 */
      }
      break;

    case KEY_HELD:
      if (pin == GPIO_PIN_SET)
      {
        g_key_time_ms = now_ms;
        g_key_state = KEY_DEBOUNCE_RELEASE;
      }
      break;

    case KEY_DEBOUNCE_RELEASE:
      if (pin == GPIO_PIN_RESET)       /* 释放抖动，仍按“按住”处理 */
      {
        g_key_state = KEY_HELD;
      }
      else if ((uint32_t)(now_ms - g_key_time_ms) >= KEY_DEBOUNCE_MS)
      {
        g_key_state = KEY_IDLE;
      }
      break;

    default:
      g_key_state = KEY_IDLE;
      break;
  }
#endif /* FIXED_DUTY_TEST */
}

/* 灯效更新：按毫秒时间条件修改 CCR1，不使用阻塞延时 */
static void effect_update(uint32_t now_ms)
{
#if FIXED_DUTY_TEST
  /* 任务1：固定占空比测试，停用三种灯效，每 3 s 换一档 */
  if ((uint32_t)(now_ms - g_fixed_time_ms) >= FIXED_DUTY_STEP_MS)
  {
    g_fixed_time_ms = now_ms;
    g_fixed_index = (uint8_t)((g_fixed_index + 1u) % 4u);
    pwm_set(g_fixed_ccr[g_fixed_index]);
  }
#else
  switch (g_mode)
  {
    case MODE_BLINK:
      if ((uint32_t)(now_ms - g_last_blink_ms) >= BLINK_HALF_MS)
      {
        g_last_blink_ms = now_ms;
        g_ccr = (g_ccr == PWM_MIN) ? PWM_MAX : PWM_MIN;
        pwm_set(g_ccr);
      }
      break;

    case MODE_BREATH:
      if ((uint32_t)(now_ms - g_last_breath_ms) >= BREATH_INTERVAL_MS)
      {
        int32_t next;

        g_last_breath_ms = now_ms;
        next = (int32_t)g_ccr + (int32_t)g_breath_dir * BREATH_STEP;

        if (next >= (int32_t)PWM_MAX)
        {
          next = (int32_t)PWM_MAX;
          g_breath_dir = -1;
        }
        else if (next <= (int32_t)PWM_MIN)
        {
          next = (int32_t)PWM_MIN;
          g_breath_dir = 1;
        }

        g_ccr = (uint16_t)next;
        pwm_set(g_ccr);
      }
      break;

    case MODE_NORMAL:
    default:
      /* 常亮由 led_mode_enter() 一次写入 CCR1=800，无需周期修改 */
      break;
  }
#endif
}

/* TIM6 1 ms 中断：只更新应用时间计数，不做消抖和灯效 */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM6)
  {
    g_tick_ms++;
  }
}

/* PE0 下降沿中断回调：只记录候选事件，不做延时和模式处理 */
void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
  if (GPIO_Pin == GPIO_PIN_0)
  {
    g_key_edge = 1u;
  }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_TIM6_Init();
  MX_TIM10_Init();
  /* USER CODE BEGIN 2 */
  uint32_t now_ms = 0;
  uint32_t last_scan_ms = 0;

  HAL_TIM_Base_Start_IT(&htim6);                 /* 启动 1 ms 应用节拍 */
  HAL_TIM_PWM_Start(&htim10, TIM_CHANNEL_1);     /* 启动 10 kHz PWM 输出 */

  /* 上电默认常亮 */
  led_mode_enter(MODE_NORMAL, g_tick_ms);

#if FIXED_DUTY_TEST
  /* 任务1：覆盖为上电 CCR1=0，之后每 3 s 自动换一档 */
  g_fixed_time_ms = g_tick_ms;
  pwm_set(g_fixed_ccr[0]);
#endif
  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* 以 1 ms 节拍采样：按键消抖和灯效更新都在主循环完成 */
    now_ms = g_tick_ms;
    if (now_ms != last_scan_ms)
    {
      last_scan_ms = now_ms;
      key_scan(now_ms);
      effect_update(now_ms);
    }

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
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

  /** Initializes the CPU, AHB and APB buses clocks
  */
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

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
