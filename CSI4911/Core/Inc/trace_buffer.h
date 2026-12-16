#ifndef TRACE_BUFFER_H
#define TRACE_BUFFER_H

#include <stdbool.h>
#include <stdint.h>

/* C0: no trace; C1: task trace; C2: task/ISR/mutex, local drain;
 * C3: full trace and UART. Build all configurations from clean sources. */
#ifndef CSI4900_TRACE_PROFILE
#define CSI4900_TRACE_PROFILE 3
#endif
#if CSI4900_TRACE_PROFILE < 0 || CSI4900_TRACE_PROFILE > 3
#error Invalid CSI4900_TRACE_PROFILE
#endif

typedef enum
{
  TRACE_EVENT_TASK_SWITCH_IN = 1U,
  TRACE_EVENT_TASK_SWITCH_OUT = 2U,
  TRACE_EVENT_CYCLE_BEGIN = 3U,
  TRACE_EVENT_CYCLE_END = 4U,
  TRACE_EVENT_ISR_ENTER = 5U,
  TRACE_EVENT_ISR_EXIT = 6U,
  TRACE_EVENT_LOSS = 7U,
  /* type 8 remains reserved for legacy TIMER_ISR */
  TRACE_EVENT_RELEASE = 9U,
  TRACE_EVENT_COMPLETE = 10U,
  TRACE_EVENT_BLOCK = 11U,
  TRACE_EVENT_UNBLOCK = 12U,
  TRACE_EVENT_MUTEX_TAKE = 13U,
  TRACE_EVENT_MUTEX_GIVE = 14U
} TraceEventType;

enum
{
  TRACE_TIMER_INTERRUPT_ID = 7U
};

typedef struct
{
  uint32_t timestamp;
  uint32_t sequence;
  uint32_t objectId;
  uint32_t parameter;
  uint8_t type;
} TraceEvent;

void Trace_Init(void);
bool TraceBuffer_Pop(TraceEvent *event);
uint32_t TraceBuffer_GetOverflowCount(void);
uint32_t TraceBuffer_GetCount(void);
void Trace_OnTaskSwitchedIn(void);
void Trace_OnTaskSwitchedOut(void);
void Trace_OnTimerInterruptEnter(void);
void Trace_OnTimerInterruptExit(void);
void Trace_OnCycleBegin(void);
void Trace_OnCycleEnd(void);
void Trace_OnTaskReady(const char *name);
void Trace_OnPeriodicDelay(void);
void Trace_OnWorkDelay(void);
void Trace_RegisterMutex(void *mutex);
void Trace_OnMutexBlock(void *mutex);
void Trace_OnMutexTake(void *mutex);
void Trace_OnMutexGive(void *mutex);
void Trace_OnIsrEnter(uint32_t id);
void Trace_OnIsrExit(uint32_t id);

#endif
