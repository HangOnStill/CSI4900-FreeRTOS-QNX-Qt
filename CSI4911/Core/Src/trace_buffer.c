#include "trace_buffer.h"

#include "FreeRTOS.h"
#include "task.h"
#include "stm32l5xx.h"
#include <string.h>

#define TRACE_BUFFER_CAPACITY 128U

static TraceEvent traceBuffer[TRACE_BUFFER_CAPACITY];
static volatile uint32_t traceHead;
static volatile uint32_t traceTail;
static volatile uint32_t traceSequence;
static volatile uint32_t traceOverflowCount;
static uint32_t reportedOverflow;
static void *demoMutex;
static int traceInitialized;
typedef struct { const char *name; int started,open,expect_delay,delayed,mutex_wait; } JobState;
static JobState jobs[]={{"SensorTask",0,0,0,0,0},{"ControlTask",0,0,0,0,0},
                        {"LoggerTask",0,0,0,0,0},{"CommunicationTask",0,0,0,0,0}};
static JobState *job_for(const char *name)
{
  if(!name)return NULL;
  for(unsigned i=0;i<sizeof(jobs)/sizeof(jobs[0]);++i)
    if(strcmp(name,jobs[i].name)==0)return &jobs[i];
  return NULL;
}
static uint32_t hash_name(const char *name)
{
  uint32_t hash=2166136261U;
  while(*name){hash^=(uint8_t)*name++;hash*=16777619U;}
  return hash;
}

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
  if(CSI4900_TRACE_PROFILE==0)return;
  if(CSI4900_TRACE_PROFILE==1 && (type==TRACE_EVENT_ISR_ENTER || type==TRACE_EVENT_ISR_EXIT ||
      type==TRACE_EVENT_MUTEX_TAKE || type==TRACE_EVENT_MUTEX_GIVE))return;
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
  traceInitialized = 1;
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
/* Job readiness is captured by the kernel ready-list hook, not inferred
 * from a switch. The no-delay fallback represents immediate self-release. */
void Trace_OnTaskReady(const char *name)
{
  if(!traceInitialized)return;
  JobState *j=job_for(name);
  if(!j)return;
  uint32_t saved=trace_lock();
  if(j->mutex_wait){
    j->mutex_wait=0;Trace_Record(TRACE_EVENT_UNBLOCK,hash_name(name),0);
  }else if(!j->started || j->delayed){
    j->started=1;j->open=1;j->delayed=j->expect_delay=0;
    Trace_Record(TRACE_EVENT_RELEASE,hash_name(name),0);
  }
  trace_unlock(saved);
}
void Trace_OnPeriodicDelay(void)
{
  if(!traceInitialized)return;
  JobState *j=job_for(pcTaskGetName(NULL));
  if(j && j->expect_delay){j->delayed=1;j->expect_delay=0;}
}
void Trace_OnWorkDelay(void)
{
  if(!traceInitialized)return;
  const char *name=pcTaskGetName(NULL);JobState *j=job_for(name);
  uint32_t saved=trace_lock();
  if(j && j->open && !j->mutex_wait){
    j->mutex_wait=1;Trace_Record(TRACE_EVENT_BLOCK,hash_name(name),0U);
  }
  trace_unlock(saved);
}
void Trace_OnCycleBegin(void)
{
  const char *name=pcTaskGetName(NULL);JobState *j=job_for(name);
  uint32_t saved=trace_lock();
  if(j && !j->open){
    j->started=j->open=1;j->expect_delay=j->delayed=0;
    Trace_Record(TRACE_EVENT_RELEASE,hash_name(name),0);
  }
  Trace_Record(TRACE_EVENT_CYCLE_BEGIN,hash_name(name),0);
  trace_unlock(saved);
}
void Trace_OnCycleEnd(void)
{
  const char *name=pcTaskGetName(NULL);JobState *j=job_for(name);
  uint32_t saved=trace_lock();
  /* CYCLE_END is the explicit application-work completion marker. */
  Trace_Record(TRACE_EVENT_CYCLE_END,hash_name(name),0);
  if(j){j->open=0;j->expect_delay=1;}
  trace_unlock(saved);
}
void Trace_RegisterMutex(void *mutex){demoMutex=mutex;}
void Trace_OnMutexBlock(void *mutex)
{
  if(!traceInitialized || !demoMutex || mutex!=demoMutex)return;
  const char *name=pcTaskGetName(NULL);JobState *j=job_for(name);
  if(j && !j->mutex_wait){j->mutex_wait=1;Trace_Record(TRACE_EVENT_BLOCK,hash_name(name),1U);}
}
void Trace_OnMutexTake(void *mutex)
{
  if(traceInitialized && demoMutex && mutex==demoMutex)
    Trace_Record(TRACE_EVENT_MUTEX_TAKE,Trace_GetTaskId(),1U);
}
void Trace_OnMutexGive(void *mutex)
{
  if(traceInitialized && demoMutex && mutex==demoMutex)
    Trace_Record(TRACE_EVENT_MUTEX_GIVE,Trace_GetTaskId(),1U);
}
void Trace_OnIsrEnter(uint32_t id){if(traceInitialized)Trace_Record(TRACE_EVENT_ISR_ENTER,id,0U);}
void Trace_OnIsrExit(uint32_t id){if(traceInitialized)Trace_Record(TRACE_EVENT_ISR_EXIT,id,0U);}
