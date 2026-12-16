#include "trace_interrupt.h"

#include "trace_buffer.h"

static TIM_HandleTypeDef htim7;

HAL_StatusTypeDef TraceInterrupt_Init(void)
{
  RCC_ClkInitTypeDef clockConfig = {0};
  uint32_t flashLatency = 0U;
  uint32_t timerClockHz;

  HAL_RCC_GetClockConfig(&clockConfig, &flashLatency);
  timerClockHz = HAL_RCC_GetPCLK1Freq();
  if (clockConfig.APB1CLKDivider != RCC_HCLK_DIV1)
    timerClockHz *= 2U;

  if (timerClockHz < 1000U || (timerClockHz % 1000U) != 0U)
    return HAL_ERROR;

  htim7.Instance = TIM7;
  htim7.Init.Prescaler = (timerClockHz / 1000U) - 1U;
  htim7.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim7.Init.Period = 99U; /* 1000 Hz / 100 = 10 Hz */
  htim7.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim7.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;

  if (HAL_TIM_Base_Init(&htim7) != HAL_OK)
    return HAL_ERROR;

  return HAL_TIM_Base_Start_IT(&htim7);
}

void TraceInterrupt_IRQHandler(void)
{
  Trace_OnTimerInterruptEnter();
  HAL_TIM_IRQHandler(&htim7);
  Trace_OnTimerInterruptExit();
}

void HAL_TIM_Base_MspInit(TIM_HandleTypeDef *htim)
{
  if (htim->Instance == TIM7)
  {
    __HAL_RCC_TIM7_CLK_ENABLE();
    HAL_NVIC_SetPriority(TIM7_IRQn, 7U, 0U);
    HAL_NVIC_EnableIRQ(TIM7_IRQn);
  }
}
