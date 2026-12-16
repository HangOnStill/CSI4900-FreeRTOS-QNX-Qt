#include "trace_interrupt.h"
#include "trace_buffer.h"

static TIM_HandleTypeDef htim7,htim2;
static HAL_StatusTypeDef init_timer(TIM_HandleTypeDef *timer,TIM_TypeDef *instance,
                                   uint32_t clockHz,uint32_t period)
{
  timer->Instance=instance;
  timer->Init.Prescaler=clockHz/1000U-1U;
  timer->Init.CounterMode=TIM_COUNTERMODE_UP;
  timer->Init.Period=period;
  timer->Init.ClockDivision=TIM_CLOCKDIVISION_DIV1;
  timer->Init.AutoReloadPreload=TIM_AUTORELOAD_PRELOAD_DISABLE;
  if(HAL_TIM_Base_Init(timer)!=HAL_OK)return HAL_ERROR;
  return HAL_TIM_Base_Start_IT(timer);
}
HAL_StatusTypeDef TraceInterrupt_Init(void)
{
  RCC_ClkInitTypeDef cfg={0};
  uint32_t latency=0;
  HAL_RCC_GetClockConfig(&cfg,&latency);
  uint32_t clockHz=HAL_RCC_GetPCLK1Freq();
  if(cfg.APB1CLKDivider!=RCC_HCLK_DIV1)clockHz*=2U;
  if(clockHz<1000U || clockHz%1000U)return HAL_ERROR;
  if(init_timer(&htim7,TIM7,clockHz,99U)!=HAL_OK)return HAL_ERROR;
  return init_timer(&htim2,TIM2,clockHz,199U);
}
void TraceInterrupt_IRQHandler(void)
{
#if CSI4900_TRACE_PROFILE >= 2
  Trace_OnIsrEnter(7U);
#endif
  HAL_TIM_IRQHandler(&htim7);
#if CSI4900_TRACE_PROFILE >= 2
  Trace_OnIsrExit(7U);
#endif
}
void TraceInterrupt2_IRQHandler(void)
{
#if CSI4900_TRACE_PROFILE >= 2
  Trace_OnIsrEnter(2U);
#endif
  HAL_TIM_IRQHandler(&htim2);
#if CSI4900_TRACE_PROFILE >= 2
  Trace_OnIsrExit(2U);
#endif
}
void HAL_TIM_Base_MspInit(TIM_HandleTypeDef *htim)
{
  if(htim->Instance==TIM7){
    __HAL_RCC_TIM7_CLK_ENABLE();
    HAL_NVIC_SetPriority(TIM7_IRQn,7U,0U);
    HAL_NVIC_EnableIRQ(TIM7_IRQn);
  }else if(htim->Instance==TIM2){
    __HAL_RCC_TIM2_CLK_ENABLE();
    HAL_NVIC_SetPriority(TIM2_IRQn,6U,0U);
    HAL_NVIC_EnableIRQ(TIM2_IRQn);
  }
}
