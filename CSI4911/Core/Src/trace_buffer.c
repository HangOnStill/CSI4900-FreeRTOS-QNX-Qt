#include "trace_buffer.h"

#include "FreeRTOS.h"
#include "task.h"
#include "stm32l5xx.h"

#define TRACE_BUFFER_CAPACITY 128U

static TraceEvent traceBuffer[TRACE_BUFFER_CAPACITY];
static volatile uint32_t traceHead;
static volatile uint32_t traceTail;
static volatile uint32_t traceSequence;
static volatile uint32_t traceOverflowCount;
static uint32_t reportedOverflow;

/* Preserve caller interrupt mask: task hooks and TIM7 share a ring. */
static uint32_t trace_lock(void)
{
  uint32_t saved = __get_PRIMASK();
  __disable_irq();
  __DMB();
  return saved;
}
static void trace_unlock(uint32_t saved)
{
  __DMB();
  __set_PRIMASK(saved);
}

static void record_locked(uint8_t type, uint32_t objectId, uint32_t parameter)
{
  uint32_t head = traceHead;
  TraceEvent *event = &traceBuffer[head];
  event->timestamp = DWT->CYCCNT;
  event->sequence = traceSequence++;
  event->objectId = objectId;
  event->parameter = parameter;
  event->type = type;
  __DMB();
  traceHead = (head + 1U) % TRACE_BUFFER_CAPACITY;
}

static uint32_t Trace_GetTaskId(void)
{
  const char *name = pcTaskGetName(NULL);
  uint32_t hash = 2166136261U;

  while (*name != '\0')
  {
    hash ^= (uint8_t)*name;
    hash *= 16777619U;
    name++;
  }

  return hash;
}

static void Trace_Record(uint8_t type, uint32_t objectId, uint32_t parameter)
{
  uint32_t saved = trace_lock();
  if ((traceHead + 1U) % TRACE_BUFFER_CAPACITY == traceTail)
  {
    if (traceOverflowCount != UINT32_MAX) traceOverflowCount++;
  }
  else
    record_locked(type, objectId, parameter);
  trace_unlock(saved);
}

void Trace_Init(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  traceHead = 0U;
  traceTail = 0U;
  traceSequence = 0U;
  traceOverflowCount = 0U;
  reportedOverflow = 0U;
}

bool TraceBuffer_Pop(TraceEvent *event)
{
  if (event == NULL) return false;
  uint32_t saved = trace_lock();
  uint32_t tail = traceTail;
  if (tail == traceHead)
  {
    trace_unlock(saved);
    return false;
  }
  *event = traceBuffer[tail];
  traceTail = (tail + 1U) % TRACE_BUFFER_CAPACITY;
  /* Append cumulative loss after older queued events, using the freed slot. */
  if (reportedOverflow != traceOverflowCount)
  {
    record_locked(TRACE_EVENT_LOSS, traceOverflowCount, 0U);
    reportedOverflow = traceOverflowCount;
  }
  trace_unlock(saved);
  return true;
}

uint32_t TraceBuffer_GetOverflowCount(void)
{
  return traceOverflowCount;
}

uint32_t TraceBuffer_GetCount(void)
{
  uint32_t head = traceHead;
  uint32_t tail = traceTail;

  if (head >= tail)
  {
    return head - tail;
  }

  return TRACE_BUFFER_CAPACITY - tail + head;
}

void Trace_OnTaskSwitchedIn(void)
{
  Trace_Record(TRACE_EVENT_TASK_SWITCH_IN, Trace_GetTaskId(),
               (uint32_t)uxTaskPriorityGet(NULL));
}

void Trace_OnTaskSwitchedOut(void)
{
  Trace_Record(TRACE_EVENT_TASK_SWITCH_OUT, Trace_GetTaskId(),
               (uint32_t)uxTaskPriorityGet(NULL));
}

void Trace_OnTimerInterruptEnter(void)
{
  Trace_Record(TRACE_EVENT_ISR_ENTER, TRACE_TIMER_INTERRUPT_ID, 0U);
}
void Trace_OnTimerInterruptExit(void)
{
  Trace_Record(TRACE_EVENT_ISR_EXIT, TRACE_TIMER_INTERRUPT_ID, 0U);
}
void Trace_OnCycleBegin(void)
{
  Trace_Record(TRACE_EVENT_CYCLE_BEGIN, Trace_GetTaskId(), 0U);
}
void Trace_OnCycleEnd(void)
{
  Trace_Record(TRACE_EVENT_CYCLE_END, Trace_GetTaskId(), 0U);
}
