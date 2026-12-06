#ifndef TASK_UDP_ECHO_H
#define TASK_UDP_ECHO_H

#ifdef __cplusplus
extern "C" {
#endif

/* Create the UDP echo server thread.
 * Call it after LwipApp_Init(), because the lwIP core must already be running. */
void TaskUdpEcho_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* TASK_UDP_ECHO_H */
