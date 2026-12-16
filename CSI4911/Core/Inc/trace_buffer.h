#ifndef TRACE_BUFFER_H
#define TRACE_BUFFER_H

#include <stdbool.h>
#include <stdint.h>

typedef enum
{
  TRACE_EVENT_TASK_SWITCH_IN = 1U,
  TRACE_EVENT_TASK_SWITCH_OUT = 2U,
  TRACE_EVENT_CYCLE_BEGIN = 3U,
  TRACE_EVENT_CYCLE_END = 4U,
  TRACE_EVENT_ISR_ENTER = 5U,
  TRACE_EVENT_ISR_EXIT = 6U,
  TRACE_EVENT_LOSS = 7U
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

#endif
