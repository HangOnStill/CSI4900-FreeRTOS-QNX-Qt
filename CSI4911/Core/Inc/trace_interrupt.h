#ifndef TRACE_INTERRUPT_H
#define TRACE_INTERRUPT_H

#include "stm32l5xx_hal.h"

HAL_StatusTypeDef TraceInterrupt_Init(void);
void TraceInterrupt_IRQHandler(void);
void TraceInterrupt2_IRQHandler(void);

#endif
