#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
/*
 * STM32 v1 trace-frame collector for offline fixtures or QNX serial devices.
 *
 * Output is timestamp_us,EVENT,id for the existing R2 normalized-event CLI.
 */
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <limits.h>
#include "trace_metrics_v2.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET UdpSocket;
#define INVALID_UDP_SOCKET INVALID_SOCKET
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
typedef int UdpSocket;
#define INVALID_UDP_SOCKET (-1)
#endif

#ifndef _WIN32
#include <termios.h>
#endif

#define UDP_LINE_BUFFER_SIZE 160U
#define FRAME_SYNC_0 0xA5U
#define FRAME_SYNC_1 0x5AU
#define PROTOCOL_VERSION 2U
#define ACCEPT_VERSION(v) ((v) == 1U || (v) == PROTOCOL_VERSION)
#define HEADER_SIZE 10U
#define EVENT_SIZE 13U
#define MAX_FRAME_SIZE 118U
#define READ_BUFFER_SIZE 1024U
#define TIMER_ISR_EVENT_TYPE 8U
#define TIMER_ISR_EVENT_ID 1U

typedef struct
{
  uint32_t serial;
  uint32_t cycles;
  uint32_t previous_cycles;
  uint64_t timestamp_us;
  uint32_t cycle_remainder;
  int previous_cycles_valid;
  int frame_count;
  int crc_error_count;
  int frame_gap_count;
  int invalid_frame_count;
  uint32_t task_map[256];
  int task_map_count;
} Collector;

typedef struct
{
  FILE *text_output;
  UdpSocket socket;
  struct sockaddr_in address;
  int udp_enabled;
  int udp_legacy;
  uint64_t last_timestamp;
  uint64_t udp_sequence;
  char session[64];
  m2_engine metrics;
  FILE *metrics_log;
  int metrics_enabled,udp_metrics;
  uint64_t metric_sent_us;
  int metric_sent;
} EventOutput;

static uint16_t read_u16(const uint8_t *p)
{
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32(const uint8_t *p)
{
  return (uint32_t)p[0] |
         ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint16_t crc16(const uint8_t *data, size_t length)
{
  uint16_t crc = 0xFFFFU;
  for (size_t i = 0; i < length; ++i)
  {
    crc ^= (uint16_t)data[i] << 8;
    for (uint8_t bit = 0; bit < 8; ++bit)
    {
      crc = (crc & 0x8000U) ? (uint16_t)((crc << 1) ^ 0x1021U)
                            : (uint16_t)(crc << 1);
    }
  }
  return crc;
}

static uint32_t fnv1a(const char *text)
{
  uint32_t hash = 2166136261U;
  while (*text)
  {
    hash ^= (uint8_t)*text++;
    hash *= 16777619U;
  }
  return hash;
}

static void init_default_task_map(Collector *c)
{
  c->task_map[0] = fnv1a("SensorTask");
  c->task_map[1] = fnv1a("ControlTask");
  c->task_map[2] = fnv1a("LoggerTask");
  c->task_map[3] = fnv1a("CommunicationTask");
  c->task_map[4] = fnv1a("IDLE"); /* verify deployed idle name */
  c->task_map_count = 5;
}

static int map_object(Collector *c, uint32_t object_hash)
{
  for (int i = 0; i < c->task_map_count; ++i)
  {
    if (c->task_map[i] == object_hash)
      return i + 1;
  }
  if (c->task_map_count < 256)
  {
    c->task_map[c->task_map_count++] = object_hash;
    return c->task_map_count;
  }
  return -1;
}

/* Metric snapshots have their own record prefix and refer to the latest
 * event sequence. They do not consume event sequence numbers. */
static int send_snapshot(EventOutput *out,const char *packet,size_t length)
{
#ifdef _WIN32
  int n=sendto(out->socket,packet,(int)length,0,(const struct sockaddr *)&out->address,(int)sizeof(out->address));
  return n==SOCKET_ERROR || (size_t)n!=length?-1:0;
#else
  ssize_t n=sendto(out->socket,packet,length,0,(const struct sockaddr *)&out->address,(socklen_t)sizeof(out->address));
  return n<0 || (size_t)n!=length?-1:0;
#endif
}
static int feed_metrics(EventOutput *out,uint64_t timestamp,const char *name,int id)
{
  if(!out->metrics_enabled)return 0;
  m2_event event={0};event.ts=timestamp;event.id=id;
  if(strcmp(name,"GAP")==0 || strcmp(name,"TRACE_LOSS")==0 || strcmp(name,"TIMER_ISR")==0){
    event.type=M2_GAP;event.id=-1;
  }else if(m2_parse_type(name,&event.type)!=0)return 0;
  if(out->metrics.started && (timestamp<out->metrics.previous ||
                             timestamp-out->metrics.previous>60000000ULL)){
    fprintf(out->metrics_log,"M2_CLOCK_DISCONTINUITY,ts_us=%" PRIu64 "\n",timestamp);
    m2_init(&out->metrics,out->metrics_log,100000U);
    m2_config_live_defaults(&out->metrics);out->metric_sent=0;
  }
  /* Invalid transitions are reported by the engine; keep the collector running. */
  (void)m2_feed(&out->metrics,&event);
  return fflush(out->metrics_log)!=0 || ferror(out->metrics_log)?-1:0;
}
static void publish_metrics(EventOutput *out)
{
  m2_engine *m=&out->metrics;
  if(!out->udp_metrics || !out->metrics_enabled || !m->started)return;
  if(out->metric_sent && m->previous-out->metric_sent_us<250000U)return;
  out->metric_sent=1;out->metric_sent_us=m->previous;
  char b[512];uint64_t misses=0;
  for(int id=1;id<=4;id++)misses+=m->tasks[id].deadline_misses;
  int n=snprintf(b,sizeof(b),"M2,%s,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
    out->session,out->udp_sequence,m->previous-m->first,m->task_total,m->isr_total,m->idle_total,m->unknown_total,m->warnings,misses);
  if(n>0 && (size_t)n<sizeof(b)) (void)send_snapshot(out,b,(size_t)n);
  for(int id=1;id<=4;id++){
    m2_task *t=&m->tasks[id];
    n=snprintf(b,sizeof(b),"M2_TASK,%s,%" PRIu64 ",%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
      out->session,out->udp_sequence,id,t->jobs,t->total_job_cpu_us,t->total_response_us,t->total_block_us,t->max_jitter_us,t->deadline_misses,t->invalid_jobs);
    if(n>0 && (size_t)n<sizeof(b)) (void)send_snapshot(out,b,(size_t)n);
  }
}
static int emit_line(EventOutput *out, const char *line, size_t length)
{
#ifdef _WIN32
  int sent;
#else
  ssize_t sent;
#endif

  if (fwrite(line, 1, length, out->text_output) != length ||
      fflush(out->text_output) != 0)
  {
    fprintf(stderr, "Failed to write normalized event output\n");
    return -1;
  }

  if (!out->udp_enabled)
    return 0;

  char packet[UDP_LINE_BUFFER_SIZE];
  if (!out->udp_legacy)
  {
    int n = snprintf(packet, sizeof(packet), "%.*s,%s,%" PRIu64 "\n",
                     (int)(length - 1U), line, out->session, ++out->udp_sequence);
    if (n < 0 || (size_t)n >= sizeof(packet)) return -1;
    line = packet;
    length = (size_t)n;
  }
#ifdef _WIN32
  sent = sendto(out->socket, line, (int)length, 0,
                (const struct sockaddr *)&out->address,
                (int)sizeof(out->address));
  if (sent == SOCKET_ERROR)
  {
    fprintf(stderr, "UDP sendto failed with Winsock error %d\n",
            WSAGetLastError());
    return -1;
  }
#else
  sent = sendto(out->socket, line, length, 0,
                (const struct sockaddr *)&out->address,
                (socklen_t)sizeof(out->address));
  if (sent < 0)
  {
    fprintf(stderr, "UDP sendto failed: %s\n", strerror(errno));
    return -1;
  }
#endif

  if ((size_t)sent != length)
  {
    fprintf(stderr, "UDP sendto wrote %d of %u bytes\n",
            (int)sent, (unsigned int)length);
    return -1;
  }
  publish_metrics(out);
  return 0;
}

static int emit_gap(EventOutput *out)
{
  char line[UDP_LINE_BUFFER_SIZE];
  int n = snprintf(line, sizeof(line), "%" PRIu64 ",GAP,-1\n", out->last_timestamp);
  if (n < 0 || (size_t)n >= sizeof(line)) return -1;
  if(feed_metrics(out,out->last_timestamp,"GAP",-1)!=0)return -1;
  return emit_line(out, line, (size_t)n);
}

static int emit_event(EventOutput *out, uint64_t timestamp_us,
                      const char *event_name, int id)
{
  char line[UDP_LINE_BUFFER_SIZE];
  out->last_timestamp = timestamp_us;
  int length = snprintf(line, sizeof(line), "%" PRIu64 ",%s,%d\n",
                        timestamp_us, event_name, id);
  if (length < 0 || (size_t)length >= sizeof(line))
  {
    fprintf(stderr, "Normalized event line exceeded its buffer\n");
    return -1;
  }
  if(feed_metrics(out,timestamp_us,event_name,id)!=0)return -1;
  return emit_line(out, line, (size_t)length);
}

static uint64_t cycles_to_us(Collector *c, uint32_t cycles, uint32_t cycles_per_us)
{
  if (!c->previous_cycles_valid)
  {
    c->previous_cycles = cycles;
    c->previous_cycles_valid = 1;
    /* Rebase a source restart without inventing its missing duration. */
    c->cycle_remainder = 0;
  }
  else
  {
    uint32_t delta;
    if (cycles >= c->previous_cycles)
      delta = cycles - c->previous_cycles;
    else
      delta = UINT32_MAX - c->previous_cycles + cycles + 1U;
    uint64_t numerator = (uint64_t)c->cycle_remainder + delta;
    c->timestamp_us += numerator / cycles_per_us;
    c->cycle_remainder = (uint32_t)(numerator % cycles_per_us);
    c->previous_cycles = cycles;
  }
  return c->timestamp_us;
}

static int parse_frame(Collector *c, const uint8_t *frame, size_t size,
                       EventOutput *out, uint32_t cycles_per_us)
{
  if (size < HEADER_SIZE || frame[0] != FRAME_SYNC_0 || frame[1] != FRAME_SYNC_1)
  {
    c->invalid_frame_count++;
    return -1;
  }
  if (!ACCEPT_VERSION(frame[2]))
  {
    c->invalid_frame_count++;
    return -1;
  }

  uint16_t declared_length = read_u16(&frame[3]);
  uint32_t frame_sequence = read_u32(&frame[5]);
  uint8_t event_count = frame[9];
  uint16_t expected_length = (uint16_t)(10U + (uint16_t)event_count * EVENT_SIZE);

  if (declared_length != expected_length ||
      size != (size_t)(2U + declared_length) ||
      event_count > 8U)
  {
    c->invalid_frame_count++;
    if (emit_gap(out) != 0)
      return -2;
    return -1;
  }

  size_t crc_offset = 10U + (size_t)event_count * EVENT_SIZE;
  if (crc_offset + 2U != size)
  {
    c->invalid_frame_count++;
    if (emit_gap(out) != 0)
      return -2;
    return -1;
  }

  uint16_t received_crc = read_u16(&frame[crc_offset]);
  uint16_t calculated_crc = crc16(&frame[2], crc_offset - 2U);
  if (received_crc != calculated_crc)
  {
    c->crc_error_count++;
    if (emit_gap(out) != 0)
      return -2;
    return -1;
  }

  if (c->frame_count != 0 && frame_sequence != c->serial + 1U)
  {
    c->frame_gap_count++;
    if (frame_sequence == 0U) c->previous_cycles_valid = 0;
    if (emit_gap(out) != 0)
      return -2;
  }
  c->serial = frame_sequence;
  c->frame_count++;

  for (uint8_t i = 0; i < event_count; ++i)
  {
    const uint8_t *event = &frame[10U + (size_t)i * EVENT_SIZE];
    uint8_t type = event[0];
    uint32_t object_hash = read_u32(&event[1]);
    uint32_t cycles = read_u32(&event[5]);
    uint64_t timestamp_us = cycles_to_us(c, cycles, cycles_per_us);

    if (type == 1U || type == 2U ||
        (frame[2] == 2U && (type == 3U || type == 4U)))
    {
      static const char *names[] = {"", "SWITCH_IN", "SWITCH_OUT", "CYCLE_BEGIN", "CYCLE_END"};
      int id = map_object(c, object_hash);
      if (id > 0)
      {
        if (emit_event(out, timestamp_us, names[type], id) != 0) return -2;
      }
      else if (emit_gap(out) != 0) return -2;
    }
    else if (frame[2] == 2U && type >= 9U && type <= 14U)
    {
      static const char *names[]={"RELEASE","COMPLETE","BLOCK","UNBLOCK","MUTEX_TAKE","MUTEX_GIVE"};
      int id=map_object(c,object_hash);
      if(id>0){if(emit_event(out,timestamp_us,names[type-9U],id)!=0)return -2;}
      else if(emit_gap(out)!=0)return -2;
    }
    else if (frame[2] == 2U && (type == 5U || type == 6U) && (object_hash == 7U || object_hash == 2U))
    {
      if (emit_event(out, timestamp_us, type == 5U ? "ISR_ENTER" : "ISR_EXIT", (int)object_hash) != 0) return -2;
    }
    else if (frame[2] == 2U && type == 7U)
    {
      int count = object_hash > (uint32_t)INT_MAX ? INT_MAX : (int)object_hash;
      if (emit_event(out, timestamp_us, "TRACE_LOSS", count) != 0) return -2;
    }
    else if (frame[2] == 1U && type == TIMER_ISR_EVENT_TYPE && object_hash == TIMER_ISR_EVENT_ID)
    {
      if (emit_event(out, timestamp_us, "TIMER_ISR", (int)TIMER_ISR_EVENT_ID) != 0) return -2;
    }
    else
    {
      c->invalid_frame_count++;
      if (emit_gap(out) != 0) return -2;
    }
  }
  return 0;
}

static int configure_serial(int fd,unsigned long baud)
{
#ifdef _WIN32
  (void)fd;(void)baud;
  return -1;
#else
  struct termios settings;
  if (tcgetattr(fd, &settings) != 0)
    return -1;
  cfmakeraw(&settings);
  speed_t speed;
  switch(baud){
    case 115200UL:speed=B115200;break;
#ifdef B230400
    case 230400UL:speed=B230400;break;
#endif
#ifdef B460800
    case 460800UL:speed=B460800;break;
#endif
    default:errno=EINVAL;return -1;
  }
  if(cfsetispeed(&settings,speed)!=0 || cfsetospeed(&settings,speed)!=0)return -1;
  settings.c_cflag |= CLOCAL | CREAD;
  settings.c_cflag &= ~CSTOPB;
  settings.c_cflag &= ~PARENB;
  settings.c_cflag &= ~CSIZE;
  settings.c_cflag |= CS8;
  settings.c_cc[VMIN] = 0;
  settings.c_cc[VTIME] = 1; /* poll every 100 ms even on an idle line */
  if (tcsetattr(fd, TCSANOW, &settings) != 0)
    return -1;
  tcflush(fd, TCIFLUSH);
  return 0;
#endif
}

static int read_source(int fd, uint8_t *buffer, size_t size)
{
  ssize_t n = read(fd, buffer, size);
  if (n < 0)
  {
    if (errno == EINTR)
      return 0;
    return -1;
  }
  return (int)n;
}

static uint64_t monotonic_ms(void)
{
#ifdef _WIN32
  return GetTickCount64();
#else
  struct timespec t;
  if(clock_gettime(CLOCK_MONOTONIC,&t)!=0)return 0;
  return (uint64_t)t.tv_sec*1000U+(uint64_t)t.tv_nsec/1000000U;
#endif
}
static void print_usage(const char *program)
{
  fprintf(stderr,
          "Usage: %s [--device /dev/ser2 | --fixture file]\n"
          "          [--output file] [--cycles-per-us 16]\n"
          "          [--udp-host IPv4 --udp-port PORT] [--udp-legacy]\n"
          "          [--baud 115200|230400|460800] [--metrics-output FILE] [--udp-metrics] [--duration-sec N]\n",
          program);
}

static int open_udp(EventOutput *out, const char *host, unsigned long port)
{
#ifdef _WIN32
  WSADATA data;
  if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
  {
    fprintf(stderr, "WSAStartup failed\n");
    return -1;
  }
#endif

  memset(&out->address, 0, sizeof(out->address));
  out->address.sin_family = AF_INET;
  out->address.sin_port = htons((uint16_t)port);
  if (inet_pton(AF_INET, host, &out->address.sin_addr) != 1)
  {
    fprintf(stderr, "Invalid IPv4 address: %s\n", host);
#ifdef _WIN32
    WSACleanup();
#endif
    return -1;
  }

  out->socket = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (out->socket == INVALID_UDP_SOCKET)
  {
#ifdef _WIN32
    fprintf(stderr, "UDP socket creation failed with Winsock error %d\n",
            WSAGetLastError());
    WSACleanup();
#else
    fprintf(stderr, "UDP socket creation failed: %s\n", strerror(errno));
#endif
    return -1;
  }
  out->udp_enabled = 1;
  fprintf(stderr, "Forwarding normalized events to %s:%lu via UDP\n",
          host, port);
  return 0;
}

static void close_udp(EventOutput *out)
{
  if (!out->udp_enabled)
    return;
#ifdef _WIN32
  closesocket(out->socket);
  WSACleanup();
#else
  close(out->socket);
#endif
  out->udp_enabled = 0;
}

int main(int argc, char **argv)
{
  const char *device = "/dev/ser2";
  const char *fixture = NULL;
  const char *output_path = NULL;
  const char *udp_host = NULL;
  const char *metrics_path = NULL;
  unsigned long baud = 115200UL;
  unsigned long duration_sec=0;
  int udp_metrics=0;
  unsigned long udp_port = 0UL;
  int udp_legacy = 0;
  uint32_t cycles_per_us = 16U;
  Collector c;
  memset(&c, 0, sizeof(c));
  init_default_task_map(&c);

  for (int i = 1; i < argc; ++i)
  {
    if (strcmp(argv[i], "--device") == 0 && i + 1 < argc)
      device = argv[++i];
    else if (strcmp(argv[i], "--fixture") == 0 && i + 1 < argc)
      fixture = argv[++i];
    else if (strcmp(argv[i], "--output") == 0 && i + 1 < argc)
      output_path = argv[++i];
    else if (strcmp(argv[i], "--udp-host") == 0 && i + 1 < argc)
      udp_host = argv[++i];
    else if (strcmp(argv[i], "--metrics-output") == 0 && i + 1 < argc)
      metrics_path=argv[++i];
    else if (strcmp(argv[i], "--udp-metrics") == 0)
      udp_metrics=1;
    else if(strcmp(argv[i],"--duration-sec")==0 && i+1<argc){
      char *end=NULL;errno=0;duration_sec=strtoul(argv[++i],&end,10);
      if(errno || !end || *end || !duration_sec || duration_sec>86400UL)return 2;
    }
    else if (strcmp(argv[i], "--baud") == 0 && i+1<argc)
    {
      char *end=NULL;baud=strtoul(argv[++i],&end,10);
      if(!end || *end || (baud!=115200UL && baud!=230400UL && baud!=460800UL))return 2;
    }
    else if (strcmp(argv[i], "--udp-legacy") == 0)
      udp_legacy = 1;
    else if (strcmp(argv[i], "--udp-port") == 0 && i + 1 < argc)
    {
      char *end = NULL;
      errno = 0;
      udp_port = strtoul(argv[++i], &end, 10);
      if (errno || !end || *end || udp_port == 0UL || udp_port > 65535UL)
      {
        print_usage(argv[0]);
        return 2;
      }
    }
    else if (strcmp(argv[i], "--cycles-per-us") == 0 && i + 1 < argc)
    {
      char *end = NULL;
      errno = 0;
      unsigned long value = strtoul(argv[++i], &end, 10);
      if (errno || !end || *end || value == 0 || value > 1000)
      {
        print_usage(argv[0]);
        return 2;
      }
      cycles_per_us = (uint32_t)value;
    }
    else
    {
      print_usage(argv[0]);
      return 2;
    }
  }

  if ((fixture && duration_sec) || (udp_host == NULL) != (udp_port == 0UL) || (udp_metrics && (!udp_host || udp_legacy)) ||
      (metrics_path && output_path && strcmp(metrics_path,output_path)==0))
  {
    print_usage(argv[0]);
    return 2;
  }

  FILE *out = stdout;
  if (output_path)
  {
    out = fopen(output_path, "w");
    if (!out)
    {
      perror(output_path);
      return 1;
    }
  }

  EventOutput event_output = {0};
  event_output.text_output = out;
  event_output.udp_legacy = udp_legacy;
  /* Use platform-native time APIs; MinGW/MSVCRT need not expose timespec_get. */
#ifdef _WIN32
  FILETIME now;
  GetSystemTimeAsFileTime(&now);
  uint64_t session_ticks = ((uint64_t)now.dwHighDateTime << 32) | now.dwLowDateTime;
  snprintf(event_output.session, sizeof(event_output.session), "%" PRIu64 "-%lu",
           session_ticks, (unsigned long)GetCurrentProcessId());
#else
  struct timespec now = {0, 0};
  if (clock_gettime(CLOCK_REALTIME, &now) != 0) now.tv_sec = time(NULL);
  snprintf(event_output.session, sizeof(event_output.session), "%lld-%ld-%ld",
           (long long)now.tv_sec, (long)now.tv_nsec, (long)getpid());
#endif
  event_output.socket = INVALID_UDP_SOCKET;
  if (udp_host && open_udp(&event_output, udp_host, udp_port) != 0)
  {
    if (output_path)
      fclose(out);
    return 1;
  }

  int fd = -1;
  FILE *fixture_file = NULL;
  if (fixture)
  {
    fixture_file = fopen(fixture, "rb");
    if (!fixture_file)
    {
      perror(fixture);
      if (output_path)
        fclose(out);
      close_udp(&event_output);
      return 1;
    }
  }
  else
  {
#ifdef _WIN32
    fd = open(device, O_RDONLY);
#else
    fd = open(device, O_RDONLY | O_NOCTTY);
#endif
    if (fd < 0)
    {
      perror(device);
      if (output_path)
        fclose(out);
      close_udp(&event_output);
      return 1;
    }
    if (configure_serial(fd,baud) != 0)
    {
      fprintf(stderr, "Failed to configure %s at %lu 8N1\n", device,baud);
      close(fd);
      if (output_path)
        fclose(out);
      close_udp(&event_output);
      return 1;
    }
  }

  /* Native collection computes R2 on QNX; replay can opt in without changing
   * the legacy three-field fixture output contract. */
  event_output.metrics_enabled=!fixture || metrics_path || udp_metrics;
  event_output.udp_metrics=event_output.udp_enabled && !udp_legacy && (!fixture || udp_metrics);
  if(event_output.metrics_enabled){
#ifdef _WIN32
    const char *sink="NUL";
#else
    const char *sink="/dev/null";
#endif
    event_output.metrics_log=fopen(metrics_path?metrics_path:sink,"w");
    if(!event_output.metrics_log){
      perror(metrics_path?metrics_path:sink);
      if(fixture_file)fclose(fixture_file);else close(fd);
      if(output_path)fclose(out);
      close_udp(&event_output);
      return 1;
    }
    m2_init(&event_output.metrics,event_output.metrics_log,100000U);
    m2_config_live_defaults(&event_output.metrics);
  }
  uint8_t buffer[4096];
  size_t buffered = 0;
  int read_error = 0;
  int output_error = 0;

  const uint64_t wall_start=monotonic_ms();
  for (;;)
  {
    if(duration_sec && monotonic_ms()-wall_start >= (uint64_t)duration_sec*1000U)break;
    size_t available = sizeof(buffer) - buffered;
    int n = fixture_file
                ? (int)fread(buffer + buffered, 1, available, fixture_file)
                : read_source(fd, buffer + buffered, available);
    if (n < 0)
    {
      fprintf(stderr, "Serial read failed: %s\n", strerror(errno));
      read_error = 1;
      break;
    }
    if (n == 0 && fixture_file)
    {
      if (ferror(fixture_file) || buffered != 0)
      {
        fprintf(stderr, "Fixture read failed or trailing incomplete frame\n");
        read_error = 1;
        if (buffered && emit_gap(&event_output) != 0) output_error = 1;
      }
      break;
    }
    buffered += (size_t)n;
    /* Drain every complete frame before reading again. Retain partial frames. */
    while (buffered >= 2U)
    {
      if (buffer[0] != FRAME_SYNC_0 || buffer[1] != FRAME_SYNC_1)
      {
        size_t skip = 1U;
        while (skip + 1U < buffered &&
               !(buffer[skip] == FRAME_SYNC_0 && buffer[skip+1] == FRAME_SYNC_1))
          ++skip;
        if (skip + 1U == buffered && buffer[skip] != FRAME_SYNC_0) ++skip;
        c.invalid_frame_count++;
        if (emit_gap(&event_output) != 0) { output_error = 1; break; }
        memmove(buffer, buffer + skip, buffered - skip);
        buffered -= skip;
        continue;
      }
      if (buffered < HEADER_SIZE) break;
      uint16_t declared_length = read_u16(&buffer[3]);
      size_t frame_size = 2U + declared_length;
      if (!ACCEPT_VERSION(buffer[2]) || buffer[9] == 0U || buffer[9] > 8U ||
          declared_length != 10U + (uint16_t)buffer[9] * EVENT_SIZE ||
          frame_size > MAX_FRAME_SIZE)
      {
        c.invalid_frame_count++;
        if (emit_gap(&event_output) != 0) { output_error = 1; break; }
        memmove(buffer, buffer + 1, --buffered);
        continue;
      }
      if (buffered < frame_size) break;
      int result = parse_frame(&c, buffer, frame_size, &event_output, cycles_per_us);
      if (result == -2) { output_error = 1; break; }
      size_t consumed = result == 0 ? frame_size : 1U;
      memmove(buffer, buffer + consumed, buffered - consumed);
      buffered -= consumed;
    }
    if (output_error) break;
  }

  fprintf(stderr,"wall_elapsed_ms=%" PRIu64 ",source_elapsed_us=%" PRIu64 "\n",monotonic_ms()-wall_start,c.timestamp_us);
  fprintf(stderr,
          "frames=%d crc_errors=%d frame_gaps=%d invalid_frames=%d\n",
          c.frame_count, c.crc_error_count, c.frame_gap_count,
          c.invalid_frame_count);

  if(event_output.metrics_enabled){
    event_output.metric_sent=0;
    publish_metrics(&event_output);
    (void)m2_finish(&event_output.metrics);
    if(fclose(event_output.metrics_log)!=0)output_error=1;
  }
  if (fixture_file)
    fclose(fixture_file);
  else
    close(fd);
  if (output_path)
    fclose(out);
  close_udp(&event_output);
  return read_error || output_error || c.invalid_frame_count ||
                 c.crc_error_count
             ? 1
             : 0;
}
