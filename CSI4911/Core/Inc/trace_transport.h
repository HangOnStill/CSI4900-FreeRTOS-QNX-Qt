#ifndef TRACE_TRANSPORT_H
#define TRACE_TRANSPORT_H

#include <stdbool.h>
#include <stdint.h>

void TraceTransport_Init(void);
bool TraceTransport_RunLoopbackTest(void);
void TraceTransport_SendPending(void);
uint32_t TraceTransport_GetErrorCount(void);
uint32_t TraceTransport_GetTransmittedByteCount(void);
uint32_t TraceTransport_GetLoopbackReceiveCount(void);

#endif
