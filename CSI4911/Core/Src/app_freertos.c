/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * File Name          : freertos.c
  * Description        : Code for freertos applications
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "main.h"
#include "trace_buffer.h"
#include "trace_interrupt.h"
#include "trace_transport.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN Variables */

/* USER CODE END Variables */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN FunctionPrototypes */

/* USER CODE END FunctionPrototypes */

/* Private application code --------------------------------------------------*/
/* USER CODE BEGIN Application */
#include "cmsis_os.h" // Required for CMSIS-RTOS v2 API

/* Task function prototypes */
void StartTask_Sensor(void *argument);
void StartTask_Control(void *argument);
void StartTask_Logger(void *argument);
void StartTask_Communication(void *argument);

const osThreadAttr_t sensorTask_attributes = {
  .name = "SensorTask",
  .stack_size = 512 * 4, // Changed from 128 to 512
  .priority = (osPriority_t) osPriorityLow,
};
const osThreadAttr_t controlTask_attributes = {
  .name = "ControlTask",
  .stack_size = 512 * 4, // Changed from 128 to 512
  .priority = (osPriority_t) osPriorityNormal,
};
const osThreadAttr_t loggerTask_attributes = {
  .name = "LoggerTask",
  .stack_size = 512 * 4, // Changed from 128 to 512
  .priority = (osPriority_t) osPriorityHigh,
};
const osThreadAttr_t communicationTask_attributes = {
  .name = "CommunicationTask",
  .stack_size = 512 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};

volatile uint32_t sensorReleaseCount;
volatile uint32_t controlReleaseCount;
volatile uint32_t loggerReleaseCount;
volatile uint32_t communicationReleaseCount;
volatile uint32_t debugTraceCount;
volatile uint32_t debugTraceOverflow;
volatile uint32_t debugTransportErrors;
volatile uint32_t debugTransmittedBytes;
static SemaphoreHandle_t workMutex;
/* Identical DWT span counters in C0-C3. These measure wall/cycle span,
 * including preemption and blocking, not exclusive CPU execution. Read
 * with the target halted to avoid torn 64-bit samples. */
volatile uint32_t debugWorkSamples[4];
volatile uint64_t debugWorkCycleSum[4];
volatile uint32_t debugWorkCycleMax[4];
volatile uint32_t debugTraceProfile=CSI4900_TRACE_PROFILE;
#ifndef CSI4900_CPU_SPIN_ITERATIONS
#define CSI4900_CPU_SPIN_ITERATIONS 0U
#endif
static void MeasureWork(unsigned id,uint32_t begin)
{
  uint32_t delta=DWT->CYCCNT-begin;
  debugWorkSamples[id]++;
  debugWorkCycleSum[id]+=delta;
  if(delta>debugWorkCycleMax[id])debugWorkCycleMax[id]=delta;
}
#if CSI4900_TRACE_PROFILE > 0
#define APP_TRACE_BEGIN() Trace_OnCycleBegin()
#define APP_TRACE_END() Trace_OnCycleEnd()
#else
#define APP_TRACE_BEGIN() ((void)0)
#define APP_TRACE_END() ((void)0)
#endif
/* Opt-in deadline-overrun scenario: hold the shared mutex for 120 ticks.
 * Default run holds it briefly, so the normal demo is not deliberately overloaded. */
#ifndef CSI4900_OVERLOAD_EXPERIMENT
#define CSI4900_OVERLOAD_EXPERIMENT 0
#endif

static void RunPeriodicTask(unsigned id,volatile uint32_t *releaseCount,
                            uint32_t period,
                            GPIO_TypeDef *gpioPort,
                            uint16_t gpioPin)
{
  uint32_t nextRelease = osKernelGetTickCount();

  for (;;)
  {
    nextRelease += period;
    (*releaseCount)++;
    uint32_t begin=DWT->CYCCNT;
    APP_TRACE_BEGIN();
    if(xSemaphoreTake(workMutex,portMAX_DELAY)==pdTRUE) {
      HAL_GPIO_TogglePin(gpioPort, gpioPin);
      /* An adjustable processor-demand experiment; calibrate on hardware. */
#if CSI4900_CPU_SPIN_ITERATIONS > 0
      if(id==0U)for(volatile uint32_t i=0;i<CSI4900_CPU_SPIN_ITERATIONS;i++){__NOP();}
#endif
      /* Deliberate short contention between the periodic workers. */
      osDelay(CSI4900_OVERLOAD_EXPERIMENT ? 120U : 2U);
      xSemaphoreGive(workMutex);
    }
    APP_TRACE_END();
    MeasureWork(id,begin);
    osDelayUntil(nextRelease);
  }
}

/* This function is called automatically by main.c before the scheduler starts */
void MX_FREERTOS_Init(void) {
  Trace_Init();
  TraceTransport_Init();
  workMutex=xSemaphoreCreateMutex();
  if(!workMutex)Error_Handler();
  Trace_RegisterMutex((void *)workMutex);
  if (TraceInterrupt_Init() != HAL_OK)
    Error_Handler();
  osThreadNew(StartTask_Sensor, NULL, &sensorTask_attributes);
  osThreadNew(StartTask_Control, NULL, &controlTask_attributes);
  osThreadNew(StartTask_Logger, NULL, &loggerTask_attributes);
  osThreadNew(StartTask_Communication, NULL, &communicationTask_attributes);
}

void StartTask_Sensor(void *argument)
{
  (void)argument;
  RunPeriodicTask(0U,&sensorReleaseCount, 100U, LD1_GPIO_Port, LD1_Pin);
}

void StartTask_Control(void *argument)
{
  (void)argument;
  RunPeriodicTask(1U,&controlReleaseCount, 250U, LD2_GPIO_Port, LD2_Pin);
}

void StartTask_Logger(void *argument)
{
  (void)argument;
  RunPeriodicTask(2U,&loggerReleaseCount, 500U, LD3_GPIO_Port, LD3_Pin);
}

void StartTask_Communication(void *argument)
{
  uint32_t nextRelease = osKernelGetTickCount();

  (void)argument;
  for (;;)
  {
    nextRelease += 10U;
    communicationReleaseCount++;
    debugTraceCount = TraceBuffer_GetCount();
    debugTraceOverflow = TraceBuffer_GetOverflowCount();
    debugTransportErrors = TraceTransport_GetErrorCount();
    debugTransmittedBytes = TraceTransport_GetTransmittedByteCount();
    uint32_t begin=DWT->CYCCNT;
    APP_TRACE_BEGIN();
    TraceTransport_SendPending();
    APP_TRACE_END();
    MeasureWork(3U,begin);
    osDelayUntil(nextRelease);
  }
}

/* USER CODE END Application */

