/**
  ******************************************************************************
  * @file    task_sip.c
  * @brief   Minimal SIP listener built only on the re library.
  *          It prints every SIP request that arrives on UDP port 5060 and
  *          answers it with 501 Not Implemented (an ACK gets no answer).
  *          This is the first step of the SIP stage: receiving messages.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_sip.h"
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include <re.h>
#include <stdio.h>

#include "lwip_app.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"

/* Private define ------------------------------------------------------------*/
/* Stack size is in words (4 bytes each), because the native FreeRTOS API is used */
#define TASK_SIP_STACK_WORDS    (2048U)

/* Same numeric level as osPriorityNormal, which the lwIP threads use */
#define TASK_SIP_PRIORITY       (24U)

#define SIP_LOCAL_PORT          (5060U)

/* Private function prototypes -----------------------------------------------*/
static void TaskSip_Entry(void *argument);
static void SipFatal(const char *what, int err);
static bool SipRequestHandler(const struct sip_msg *msg, void *arg);
static void SipExitHandler(void *arg);
static void SipControlPoll(void);

/* Private functions ---------------------------------------------------------*/

/* Print the failed step and end this thread */
static void SipFatal(const char *what, int err)
{
  printf("SIP: %s failed (error %d)\r\n", what, err);
  vTaskDelete(NULL);

  for (;;)
  {
  }
}

/* Called by the re library for every SIP request that arrives */
static bool SipRequestHandler(const struct sip_msg *msg, void *arg)
{
  struct sip *sip = (struct sip *)arg;

  printf("SIP request: %.*s  (Call-ID %.*s)\r\n",
         (int)msg->met.l, msg->met.p,
         (int)msg->callid.l, msg->callid.p);

  /* An ACK must never be answered */
  if (pl_strcmp(&msg->met, "ACK") == 0)
  {
    return true;
  }

  sip_treply(NULL, sip, msg, 501, "Not Implemented");

  return true;
}

static void SipExitHandler(void *arg)
{
  (void)arg;
  printf("SIP: stack closed\r\n");
}

/* Called in every turn of the re main loop. Audio polling will be added here. */
static void SipControlPoll(void)
{
}

static void TaskSip_Entry(void *argument)
{
  struct sip *sip = NULL;
  struct sip_lsnr *lsnr = NULL;
  struct sa laddr;
  int err;

  (void)argument;

  /* Step 1: initialize the re library */
  err = libre_init();
  if (err != 0)
  {
    SipFatal("libre_init", err);
  }

  /* Step 2: create the SIP stack (no DNS client is needed for IP addresses) */
  err = sip_alloc(&sip, NULL, 32, 32, 32, "STM32-SIP", SipExitHandler, NULL);
  if (err != 0)
  {
    SipFatal("sip_alloc", err);
  }

  /* Step 3: configure and bind UDP on the Ethernet interface address. */
  sa_init(&laddr, AF_INET);
  sa_set_in(&laddr,
            (uint32_t)lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(&gnetif))),
            SIP_LOCAL_PORT);

  printf("DBG laddr: isset(addr)=%d isset(port)=%d af=%d sizeof(sa)=%u\r\n",
         (int)sa_isset(&laddr, SA_ADDR),
         (int)sa_isset(&laddr, SA_PORT),
         (int)sa_af(&laddr),
         (unsigned int)sizeof(laddr));

  {
    const uint8_t *raw = (const uint8_t *)&laddr;
    unsigned int i;

    printf("DBG laddr bytes:");
    for (i = 0U; i < 16U; i++)
    {
      printf(" %02X", (unsigned int)raw[i]);
    }
    printf("\r\n");
  }

  err = sip_transp_add(sip, SIP_TRANSP_UDP, &laddr);
  if (err != 0)
  {
    SipFatal("sip_transp_add UDP", err);
  }

  /* Step 4: ask to be called for every incoming request */
  err = sip_listen(&lsnr, sip, true, SipRequestHandler, sip);
  if (err != 0)
  {
    SipFatal("sip_listen", err);
  }

  printf("SIP: bound to UDP port %u\r\n", (unsigned int)SIP_LOCAL_PORT);

  /* Step 5: the re event loop; it returns only when re_cancel() is called */
  err = re_main(NULL, SipControlPoll, 10U);
  printf("SIP: re_main returned %d\r\n", err);

  vTaskDelete(NULL);
}

/* Public functions ----------------------------------------------------------*/
void TaskSip_Init(void)
{
  BaseType_t result;

  result = xTaskCreate(TaskSip_Entry,
                       "sip",
                       TASK_SIP_STACK_WORDS,
                       NULL,
                       TASK_SIP_PRIORITY,
                       NULL);

  configASSERT(result == pdPASS);
}
