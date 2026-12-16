#include "trace_metrics_v2.h"
#include <inttypes.h>
#include <limits.h>
#include <string.h>

/* All interval accounting is exclusive: the top ISR wins over the suspended task.
 * Unobserved scheduler intervals are UNKNOWN, never automatically called idle. */
static void warning(m2_engine *m, const char *code, int id, uint64_t ts) {
 ++m->warnings; m->had_error = 1;
 fprintf(m->out, "M2_WARN,code=%s,id=%d,ts_us=%" PRIu64 "\n",code,id,ts);
}
void m2_init(m2_engine *m, FILE *out, uint64_t window) {
 memset(m,0,sizeof(*m)); m->running=-1; m->idle_id=-1; m->out=out; m->window_us=window;
 fprintf(out,"M2_FORMAT,version=2,timebase=normalized_us,window_us=%" PRIu64
             ",model=single_core_exclusive,unknown_not_idle=1\n",window);
}
void m2_enable_live_switch_mode(m2_engine *m) { m->switch_only=1; }
int m2_config_task(m2_engine *m, int id) {
 if(id<0||id>=M2_MAX_TASKS)return -1;
 m->tasks[id].configured=1;
 return 0;
}
int m2_config_job(m2_engine *m,int id,uint64_t period,uint64_t deadline,uint64_t jitter) {
 if(!period||!deadline||m2_config_task(m,id)!=0)return -1;
 m->tasks[id].period_us=period;m->tasks[id].deadline_us=deadline;m->tasks[id].jitter_bound_us=jitter;
 return 0;
}
int m2_config_idle(m2_engine *m, int id) {
 if(m2_config_task(m,id)!=0||m->idle_id>=0)return -1;
 m->idle_id=id;return 0;
}
int m2_config_isr(m2_engine *m, int id, uint64_t budget) {
 if(id<0||id>=M2_MAX_ISRS||budget==0)return -1;
 m->isrs[id].configured=1;m->isrs[id].budget_us=budget;return 0;
}
void m2_config_live_defaults(m2_engine *m) {
 static const uint64_t periods[]={100000,250000,500000,10000};
 m2_enable_live_switch_mode(m);
 m2_config_idle(m,5);
 for(int id=1;id<M2_MAX_TASKS;id++)if(id!=5)m2_config_task(m,id);
 for(int i=0;i<4;i++)m2_config_job(m,i+1,periods[i],periods[i],2000);
 m2_config_isr(m,2,UINT64_MAX);m2_config_isr(m,7,UINT64_MAX);
}
int m2_parse_type(const char *name,m2_event_type *type) {
 static const char *names[]={"RELEASE","SWITCH_IN","SWITCH_OUT","COMPLETE","BLOCK",
                              "UNBLOCK","ISR_ENTER","ISR_EXIT","GAP","CYCLE_BEGIN","CYCLE_END","MUTEX_TAKE","MUTEX_GIVE"};
 for(int i=0;i<13;i++)if(strcmp(name,names[i])==0){*type=(m2_event_type)i;return 0;}
 return -1;
}
static int emit_window(m2_engine *m, uint64_t end) {
 uint64_t duration=end-m->window_start;
 uint64_t check=m->w_tasks+m->w_isrs+m->w_idle+m->w_unknown;
 const char *status=m->w_gap?"GAP":(m->w_unknown?"PARTIAL":"COMPLETE");
 if(check!=duration){warning(m,"WINDOW_ACCOUNTING_FAILURE",-1,end);return -1;}
 fprintf(m->out,"M2_WINDOW,start_us=%" PRIu64 ",end_us=%" PRIu64
  ",elapsed_us=%" PRIu64 ",task_us=%" PRIu64 ",isr_us=%" PRIu64
  ",idle_us=%" PRIu64 ",unknown_us=%" PRIu64
  ",busy_lower_pct=%.3f,quality=%s\n",
  m->window_start,end,duration,m->w_tasks,m->w_isrs,m->w_idle,m->w_unknown,
  duration?100.0*(double)(m->w_tasks+m->w_isrs)/(double)duration:0.0,status);
 for(int i=0;i<M2_MAX_TASKS;i++)if(m->w_task[i])
   fprintf(m->out,"M2_WINDOW_TASK,start_us=%" PRIu64 ",end_us=%" PRIu64
    ",id=%d,exclusive_us=%" PRIu64 "\n",m->window_start,end,i,m->w_task[i]);
 for(int i=0;i<M2_MAX_ISRS;i++)if(m->w_isr[i])
   fprintf(m->out,"M2_WINDOW_ISR,start_us=%" PRIu64 ",end_us=%" PRIu64
    ",id=%d,exclusive_us=%" PRIu64 "\n",m->window_start,end,i,m->w_isr[i]);
 memset(m->w_task,0,sizeof(m->w_task));
 memset(m->w_isr,0,sizeof(m->w_isr));
 m->w_tasks=m->w_isrs=m->w_idle=m->w_unknown=0;
 m->w_gap=0; m->windows++;m->window_start=end;
 return 0;
}
static int advance(m2_engine *m,uint64_t ts,int gap_before) {
 if(!m->started) {
   if(m->window_us==0||ts>UINT64_MAX-m->window_us)return -1;
   m->first=ts;m->previous=ts;m->window_start=ts;m->window_end=ts+m->window_us;
   m->started=1;
   return 0;
 }
 if(ts<m->previous){warning(m,"NON_MONOTONIC_TIMESTAMP",-1,ts);return -1;}
 if(gap_before)m->w_gap=1;
 for(uint64_t p=m->previous;p<ts;) {
   uint64_t end=ts<m->window_end?ts:m->window_end;
   uint64_t dt=end-p;
   if(!m->switch_only && m->windows>=M2_MAX_WINDOWS) {
     warning(m,"WINDOW_LIMIT_REACHED",-1,p);return -1;
   }
   if(gap_before) {
      m->w_gap=1;
      m->w_unknown+=dt;m->unknown_total+=dt;
   }else if(m->depth>0) {
      int id=m->stack[m->depth-1].id;
      m->w_isrs+=dt;m->isr_total+=dt;
      m->w_isr[id]+=dt;m->isrs[id].exclusive_us+=dt;
   }else if(m->running==m->idle_id && m->idle_id>=0) {
      m->w_idle+=dt;m->idle_total+=dt;
   }else if(m->running>=0) {
      int id=m->running;
      m->w_tasks+=dt;m->task_total+=dt;
      m->w_task[id]+=dt;m->tasks[id].cpu_us+=dt;
      if(m->switch_only && m->tasks[id].job_open)m->tasks[id].job_cpu_us+=dt;
   }else {
      m->w_unknown+=dt;m->unknown_total+=dt;
   }
   p=end;
   if(p==m->window_end) {
     if(emit_window(m,p)!=0)return -1;
     if(p>UINT64_MAX-m->window_us){warning(m,"WINDOW_END_OVERFLOW",-1,p);return -1;}
     m->window_end=p+m->window_us;
   }
 }
 m->previous=ts;
 return 0;
}
static void invalidate_live_jobs(m2_engine *m) {
 if(!m->switch_only)return;
 for(int i=0;i<M2_MAX_TASKS;i++){
   m2_task *t=&m->tasks[i];if(t->job_open)++t->invalid_jobs;
   t->job_open=t->block_open=t->has_release=t->deadline_reported=0;
 }
}
static void live_warn(m2_engine *m,const char *code,int id,uint64_t ts,uint64_t value,uint64_t limit) {
 ++m->warnings;
 fprintf(m->out,"M2_WARN,code=%s,id=%d,ts_us=%" PRIu64 ",measured_us=%" PRIu64 ",limit_us=%" PRIu64 "\n",code,id,ts,value,limit);
}
static void check_deadlines(m2_engine *m,uint64_t ts) {
 if(!m->switch_only)return;
 for(int i=0;i<M2_MAX_TASKS;i++){
   m2_task *t=&m->tasks[i];
   if(t->job_open && t->deadline_us && !t->deadline_reported && ts-t->release_us>t->deadline_us){
     t->deadline_reported=1;++t->deadline_misses;
     live_warn(m,"DEADLINE_MISS",i,ts,ts-t->release_us,t->deadline_us);
   }
 }
}
static void invalid_state(m2_engine *m,const char *reason,int id,uint64_t ts){
 warning(m,reason,id,ts);
 invalidate_live_jobs(m);
 m->running=-1;
 for(int i=0;i<M2_MAX_TASKS;i++){m->tasks[i].active=0;m->tasks[i].blocked=0;}
 for(int i=0;i<m->depth;i++)m->isrs[m->stack[i].id].incomplete++;
 m->depth=0;
}
int m2_feed(m2_engine *m,const m2_event *ev) {
 if(!ev||ev->type<M2_RELEASE||ev->type>M2_MUTEX_GIVE)return -1;
 if(!m->switch_only && ev->type>M2_GAP)return -1;
 if(advance(m,ev->ts,ev->type==M2_GAP)!=0)return -1;
 int id=ev->id;
 if(ev->type==M2_GAP){
   ++m->gaps; m->w_gap=1;
   invalidate_live_jobs(m);
   m->running=-1;
   for(int i=0;i<M2_MAX_TASKS;i++){m->tasks[i].active=0;m->tasks[i].blocked=0;}
   for(int i=0;i<m->depth;i++)m->isrs[m->stack[i].id].incomplete++;
   m->depth=0;
   fprintf(m->out,"M2_GAP,ts_us=%" PRIu64 ",quality=INVALIDATE_ALL_ACTIVE\n",ev->ts);
   return 0;
 }
 check_deadlines(m,ev->ts);
 if(ev->type==M2_ISR_ENTER){
   if(id<0||id>=M2_MAX_ISRS||!m->isrs[id].configured||m->depth>=M2_MAX_DEPTH){
     invalid_state(m,"INVALID_ISR_ENTER",id,ev->ts);return -1;
   }
   m->stack[m->depth].id=id;m->stack[m->depth].entered_us=ev->ts;
   m->depth++;return 0;
 }
 if(ev->type==M2_ISR_EXIT) {
   if(m->depth<=0||id!=m->stack[m->depth-1].id){
     invalid_state(m,"UNMATCHED_ISR_EXIT",id,ev->ts);return -1;
   }
   m->depth--;
   uint64_t inclusive=ev->ts-m->stack[m->depth].entered_us;
   m2_isr *s=&m->isrs[id];
   ++s->calls;s->inclusive_us+=inclusive;
   if(inclusive>s->max_us)s->max_us=inclusive;
   if(inclusive>s->budget_us){
     ++s->over_budget;
     fprintf(m->out,"M2_WARN,code=ISR_OVER_BUDGET,id=%d,ts_us=%" PRIu64
     ",measured_us=%" PRIu64 ",limit_us=%" PRIu64 "\n",id,ev->ts,inclusive,s->budget_us);
     ++m->warnings;
   }
   fprintf(m->out,"M2_ISR_CALL,id=%d,start_us=%" PRIu64
        ",end_us=%" PRIu64 ",inclusive_us=%" PRIu64
        ",quality=COMPLETE\n",id,m->stack[m->depth].entered_us,ev->ts,inclusive);
   return 0;
 }
 if(id<0||id>=M2_MAX_TASKS||!m->tasks[id].configured) {
   invalid_state(m,"UNKNOWN_TASK",id,ev->ts);return -1;
 }
 m2_task *t=&m->tasks[id];
 if(m->switch_only) {
   /* Job markers supplement, but do not replace, the scheduler state. */
   switch(ev->type) {
   case M2_RELEASE:
     if(id==m->idle_id)return 0;
     if(t->job_open){++t->invalid_jobs;live_warn(m,"OVERLAPPING_RELEASE",id,ev->ts,0,0);}
     if(t->has_release && t->period_us){
       uint64_t interval=ev->ts-t->last_release_us;
       uint64_t j=interval>t->period_us?interval-t->period_us:t->period_us-interval;
       ++t->jitter_samples;t->total_jitter_us+=j;if(j>t->max_jitter_us)t->max_jitter_us=j;
       if(t->jitter_bound_us && j>t->jitter_bound_us){++t->jitter_warnings;live_warn(m,"RELEASE_JITTER",id,ev->ts,j,t->jitter_bound_us);}
     }
     t->job_open=1;t->has_release=1;t->block_open=0;t->deadline_reported=0;
     t->release_us=t->last_release_us=ev->ts;t->job_cpu_us=t->job_block_us=0;return 0;
   case M2_BLOCK:
     if(t->job_open && !t->block_open){t->block_open=1;t->block_start_us=ev->ts;}return 0;
   case M2_UNBLOCK:
     if(t->job_open && t->block_open){t->job_block_us+=ev->ts-t->block_start_us;t->block_open=0;}return 0;
   case M2_CYCLE_END: case M2_COMPLETE:
     if(!t->job_open)return 0; /* old v2 markers do not establish a release */
     if(t->block_open){++t->invalid_jobs;t->job_open=t->block_open=0;return 0;}
     {
       uint64_t response=ev->ts-t->release_us;
       ++t->jobs;t->total_response_us+=response;t->total_job_cpu_us+=t->job_cpu_us;
       t->total_block_us+=t->job_block_us;if(response>t->max_response_us)t->max_response_us=response;
       fprintf(m->out,"M2_JOB,id=%d,release_us=%" PRIu64 ",end_us=%" PRIu64 ",response_us=%" PRIu64 ",cpu_us=%" PRIu64 ",blocked_us=%" PRIu64 "\n",id,t->release_us,ev->ts,response,t->job_cpu_us,t->job_block_us);
       t->job_open=0;
     }
     return 0;
   case M2_CYCLE_BEGIN:return 0;
   case M2_MUTEX_TAKE:++t->mutex_takes;return 0;
   case M2_MUTEX_GIVE:++t->mutex_gives;return 0;
   default:break;
   }
 }
 if(ev->type==M2_CYCLE_BEGIN||ev->type==M2_CYCLE_END)return 0;
 switch(ev->type) {
 case M2_RELEASE:
   if(id==m->idle_id||t->active){
     invalid_state(m,"INVALID_RELEASE",id,ev->ts);return -1;
   }
   t->active=1;t->blocked=0;break;
 case M2_SWITCH_IN:
   if(m->depth||m->running>=0||(!m->switch_only&&id!=m->idle_id&&(!t->active||t->blocked))){
     invalid_state(m,"INVALID_SWITCH_IN",id,ev->ts);return -1;
   }
   m->running=id;break;
 case M2_SWITCH_OUT:
   if(m->switch_only && m->running<0 && !m->depth)break;
   if(m->depth||m->running!=id){
     invalid_state(m,"INVALID_SWITCH_OUT",id,ev->ts);return -1;
   }
   if(m->switch_only && t->job_open && !t->block_open)++t->runnable_switchouts;
   m->running=-1;break;
 case M2_BLOCK:
   if(m->depth||id==m->idle_id||!t->active||t->blocked){
     invalid_state(m,"INVALID_BLOCK",id,ev->ts);return -1;
   }
   if(m->running==id)m->running=-1;
   t->blocked=1;break;
 case M2_UNBLOCK:
   if(id==m->idle_id||!t->active||!t->blocked){
     invalid_state(m,"INVALID_UNBLOCK",id,ev->ts);return -1;
   }
   t->blocked=0;break;
 case M2_COMPLETE:
   if(m->depth||id==m->idle_id||!t->active||t->blocked){
     invalid_state(m,"INVALID_COMPLETE",id,ev->ts);return -1;
   }
   if(m->running==id)m->running=-1;
   t->active=0;break;
 default:return -1;
 }
 return 0;
}
int m2_finish(m2_engine *m){
 if(m->started && m->previous>m->window_start)
   if(emit_window(m,m->previous)!=0)return -1;
 for(int i=0;i<m->depth;i++) {
   m->isrs[m->stack[i].id].incomplete++;
   warning(m,"UNCLOSED_ISR",m->stack[i].id,m->previous);
 }
 for(int id=0;id<M2_MAX_TASKS;id++)if(m->tasks[id].configured){
   if(m->switch_only && m->tasks[id].period_us) {
     m2_task *t=&m->tasks[id];
     fprintf(m->out,"M2_JOB_SUMMARY,id=%d,jobs=%" PRIu64 ",response_us=%" PRIu64 ",cpu_us=%" PRIu64 ",blocked_us=%" PRIu64 ",max_response_us=%" PRIu64 ",deadline_misses=%" PRIu64 ",jitter_samples=%" PRIu64 ",max_jitter_us=%" PRIu64 ",invalid=%" PRIu64 ",open=%d,mutex_takes=%" PRIu64 ",mutex_gives=%" PRIu64 ",runnable_switchouts=%" PRIu64 "\n",id,t->jobs,t->total_response_us,t->total_job_cpu_us,t->total_block_us,t->max_response_us,t->deadline_misses,t->jitter_samples,t->max_jitter_us,t->invalid_jobs,t->job_open,t->mutex_takes,t->mutex_gives,t->runnable_switchouts);
   }
   fprintf(m->out,"M2_TASK_SUMMARY,id=%d,exclusive_us=%" PRIu64
    ",role=%s\n",id,id==m->idle_id?m->idle_total:m->tasks[id].cpu_us,
       id==m->idle_id?"IDLE":"TASK");
 }
 for(int id=0;id<M2_MAX_ISRS;id++)if(m->isrs[id].configured){
   m2_isr *s=&m->isrs[id];
   fprintf(m->out,"M2_ISR_SUMMARY,id=%d,calls=%" PRIu64
   ",inclusive_us=%" PRIu64 ",exclusive_us=%" PRIu64
   ",max_inclusive_us=%" PRIu64 ",over_budget=%" PRIu64
   ",incomplete=%" PRIu64 "\n",id,s->calls,s->inclusive_us,
   s->exclusive_us,s->max_us,s->over_budget,s->incomplete);
 }
 uint64_t duration=m->started?m->previous-m->first:0;
 fprintf(m->out,"M2_SESSION,elapsed_us=%" PRIu64
  ",task_us=%" PRIu64 ",isr_us=%" PRIu64
  ",idle_us=%" PRIu64 ",unknown_us=%" PRIu64
  ",gaps=%" PRIu64 ",warnings=%" PRIu64
  ",windows=%" PRIu64 ",quality=%s\n",
  duration,m->task_total,m->isr_total,m->idle_total,m->unknown_total,
  m->gaps,m->warnings,m->windows,
  m->had_error?"ERROR":m->gaps?"GAP":m->unknown_total?"PARTIAL":"COMPLETE");
 if(m->task_total+m->isr_total+m->idle_total+m->unknown_total!=duration){
   warning(m,"SESSION_ACCOUNTING_FAILURE",-1,m->previous);return -1;
 }
 return m->had_error?1:0;
}
