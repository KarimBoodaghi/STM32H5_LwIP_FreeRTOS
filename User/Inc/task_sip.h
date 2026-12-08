#ifndef TASK_SIP_H
#define TASK_SIP_H

#ifdef __cplusplus
extern "C" {
#endif

/* Create the SIP thread (native FreeRTOS API).
 * Call it after LwipApp_Init(), because the lwIP core must already be running. */
void TaskSip_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* TASK_SIP_H */
