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
#include "sip_call.h"
#include "audio_i2s.h"
#include "tlv320aic3120.h"
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "lwip_app.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"
#include <re.h>
#include <stdio.h>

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

  /* Requests of a call belong to the session layer (sip_call.c) */
  if ((pl_strcmp(&msg->met, "INVITE") == 0) ||
      (pl_strcmp(&msg->met, "ACK") == 0) ||
      (pl_strcmp(&msg->met, "BYE") == 0) ||
      (pl_strcmp(&msg->met, "CANCEL") == 0))
  {
    return false;
  }

  printf("SIP request: %.*s  (Call-ID %.*s)\r\n",
         (int)msg->met.l, msg->met.p,
         (int)msg->callid.l, msg->callid.p);

  sip_treply(NULL, sip, msg, 501, "Not Implemented");

  return true;
}

static void SipExitHandler(void *arg)
{
  (void)arg;
  printf("SIP: stack closed\r\n");
}

/* Called in every turn of the re main loop (at least every 2 ms): moves the
 * microphone audio into RTP packets */
static void SipControlPoll(void)
{
	/* Temporary diagnostic: proves that the re loop calls this function */
	static TickType_t last_beat = 0U;
	const TickType_t now = xTaskGetTickCount();

	if ((TickType_t)(now - last_beat) >= pdMS_TO_TICKS(1000))
	{
		last_beat = now;
		/* #DEBUG printf("DBG poll alive\r\n"); */
	}

	SipCall_Poll();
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

  /* Step 3: open UDP port 5060 on the address of the Ethernet interface.
   * The re library rejects 0.0.0.0, so the real local address is needed. */
  /* sa_init() clears the structure; sa_set_in() returns void in this re version */
  sa_init(&laddr, AF_INET);
  sa_set_in(&laddr,
            (uint32_t)lwip_ntohl(ip4_addr_get_u32(netif_ip4_addr(&gnetif))),
            SIP_LOCAL_PORT);

  err = sip_transp_add(sip, SIP_TRANSP_UDP, &laddr);
  if (err != 0)
  {
    SipFatal("sip_transp_add UDP", err);
  }

  /* Step 3b: answer incoming calls (INVITE, ACK, BYE) in sip_call.c */
  err = SipCall_Init(sip, &laddr);
  if (err != 0)
  {
    SipFatal("SipCall_Init", err);
  }

  /* Step 4: ask to be called for every incoming request */
  err = sip_listen(&lsnr, sip, true, SipRequestHandler, sip);
  if (err != 0)
  {
    SipFatal("sip_listen", err);
  }

  printf("SIP: bound to UDP port %u\r\n", (unsigned int)SIP_LOCAL_PORT);

  /* Step 4b: audio hardware. The I2S clocks must run before the codec is set
   * up. A failure is not fatal: the phone then works without audio. */
  if ((Audio_Init() == 0) && (Audio_Start() == 0))
  {
    vTaskDelay(pdMS_TO_TICKS(20));

    if (Tlv320_Init() == 0)
    {
      printf("AUDIO: codec ready\r\n");
    }
    else
    {
      printf("AUDIO: Tlv320_Init failed, no audio\r\n");
    }
  }
  else
  {
    printf("AUDIO: start failed, no audio\r\n");
  }

  /* Step 5: the re event loop; it returns only when re_cancel() is called */
  err = re_main(NULL, SipControlPoll, 2U);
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
