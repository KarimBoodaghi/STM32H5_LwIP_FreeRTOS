/**
  ******************************************************************************
  * @file    sip_call.c
  * @brief   Call handling on the re sipsess and sdp modules.
  *
  * Incoming call:
  *   INVITE  ->  180 Ringing; the call button answers (200 OK with SDP),
  *               the hang-up button rejects it
  *   ACK     ->  "call established", the RTP audio starts (sip_rtp.c)
  *   BYE     ->  200 OK is sent by the re library, "call closed" is printed
  *
  * Outgoing call:
  *   call button  ->  INVITE to SIP_CALL_TARGET_URI, the remote side rings
  *   200 OK       ->  ACK is sent by the re library, the audio starts
  *
  * Hang-up button: BYE for an established call, CANCEL while dialing,
  * 603 Decline for an incoming call that is still ringing.
  *
  * The buttons post commands into a FreeRTOS queue from their interrupt.
  * SipCall_Poll() takes the commands out in the re thread, because the re
  * library may only be used from that one thread.
  *
  * Only one call at a time is supported; a second INVITE gets 486 Busy Here.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "sip_call.h"
#include "sip_rtp.h"
#include "audio_i2s.h"
#include "lwip_app.h"
#include "lwip/netif.h"
#include "lwip/ip4_addr.h"
#include "FreeRTOS.h"
#include "queue.h"
#include <stdio.h>
#include <string.h>

/* Private define ------------------------------------------------------------*/
/* First value written into the SDP; replaced by the port of the real RTP socket */
#define SIP_CALL_RTP_PORT       (10000U)

#define SIP_CALL_PTIME_MS       (20U)
#define SIP_CALL_HASH_SIZE      (32)

/* User part of the Contact and From headers */
#define SIP_CALL_CONTACT_USER   "board"

/* The SIP address the call button dials: the softphone on the PC.
 * The SIP port of tSIP must be fixed in its settings and written here. */
#define SIP_CALL_TARGET_URI     "sip:192.168.10.1:5060"

/* 1: an incoming call is answered at once, 0: it rings until the call button
 * is pressed */
#define SIP_CALL_AUTO_ANSWER    (0)

#define SIP_CALL_CMD_QUEUE_LEN  (4U)

/* Private typedef -----------------------------------------------------------*/
enum SipCallState
{
  SIP_CALL_RINGING_IN,        /* incoming call, 180 sent, waiting for the button */
  SIP_CALL_DIALING,           /* outgoing call, waiting for the remote side */
  SIP_CALL_ACTIVE             /* answered or connected */
};

struct SipCall
{
  struct sipsess *sess;       /* SIP session (dialog and transactions) */
  struct sip_rtp *rtp;        /* RTP socket of the call (sip_rtp.c) */
  struct sdp_session *sdp;    /* SDP session; owns the media object below */
  struct sdp_media *media;    /* the single audio media line */
  bool got_offer;             /* true if the INVITE carried an SDP offer */
  enum SipCallState state;
};

/* Private variables ---------------------------------------------------------*/
static struct sip *g_sip = NULL;
static struct sipsess_sock *g_sess_sock = NULL;
static struct sa g_laddr;
static struct SipCall *g_call = NULL;
static QueueHandle_t g_cmdQueue = NULL;

/* Private function prototypes -----------------------------------------------*/
static void SipCall_Destructor(void *arg);
static int  SipCall_AddMedia(struct SipCall *call);
static int  SipCall_Prepare(struct SipCall *call);
static int  SipCall_Answer(struct SipCall *call);
static void SipCall_StartOutgoing(void);
static void SipCall_Hangup(struct SipCall *call);
static void SipCall_HandleCommand(SipCallCmd_t cmd);
static void SipCall_ConnHandler(const struct sip_msg *msg, void *arg);
static int  SipCall_OfferHandler(struct mbuf **descp, const struct sip_msg *msg, void *arg);
static int  SipCall_AnswerHandler(const struct sip_msg *msg, void *arg);
static void SipCall_ProgressHandler(const struct sip_msg *msg, void *arg);
static void SipCall_EstabHandler(const struct sip_msg *msg, void *arg);
static void SipCall_CloseHandler(int err, const struct sip_msg *msg, void *arg);

/* Private functions ---------------------------------------------------------*/

/* Called by mem_deref() when the last reference to the call is released */
static void SipCall_Destructor(void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;

  mem_deref(call->sess);
  mem_deref(call->rtp);
  mem_deref(call->sdp);
}

/* Describe what this phone can receive: one audio line with G.711 PCMU */
static int SipCall_AddMedia(struct SipCall *call)
{
  int err;

  err = sdp_session_alloc(&call->sdp, &g_laddr);
  if (err != 0)
  {
    return err;
  }

  err = sdp_media_add(&call->media, call->sdp, sdp_media_audio,
                      SIP_CALL_RTP_PORT, sdp_proto_rtpavp);
  if (err != 0)
  {
    return err;
  }

  /* Static RTP payload type 0 = PCMU (G.711 mu-law). PCMA is not offered,
   * because the audio path decodes only PCMU. */
  err = sdp_format_add(NULL, call->media, false, "0", "PCMU", 8000, 1,
                       NULL, NULL, NULL, false, NULL);
  if (err != 0)
  {
    return err;
  }

  return sdp_media_set_lattr(call->media, true, sdp_attr_ptime,
                             "%u", (unsigned int)SIP_CALL_PTIME_MS);
}

/* The media description and the RTP socket of a new call (incoming or
 * outgoing); the real RTP port is written into the SDP */
static int SipCall_Prepare(struct SipCall *call)
{
  int err;

  err = SipCall_AddMedia(call);
  if (err != 0)
  {
    printf("SIP: cannot create the SDP session (error %d)\r\n", err);
    return err;
  }

  err = SipRtp_Alloc(&call->rtp, &g_laddr);
  if (err != 0)
  {
    printf("SIP: cannot open the RTP socket (error %d)\r\n", err);
    return err;
  }

  sdp_media_set_lport(call->media, SipRtp_Port(call->rtp));

  return 0;
}

/* Called by the re library when the remote side sends an offer
 * (for example a re-INVITE) and a new description is needed */
static int SipCall_OfferHandler(struct mbuf **descp, const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;
  const bool got_offer = (mbuf_get_left(msg->mb) > 0);
  int err;

  if (got_offer)
  {
    err = sdp_decode(call->sdp, msg->mb, true);
    if (err != 0)
    {
      printf("SIP: cannot decode the SDP offer (error %d)\r\n", err);
      return err;
    }

    call->got_offer = true;
  }

  return sdp_encode(descp, call->sdp, !got_offer);
}

/* Called when an SDP answer arrives: in the 200 OK of an outgoing call, or in
 * the ACK of an INVITE that had no offer */
static int SipCall_AnswerHandler(const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;

  return sdp_decode(call->sdp, msg->mb, false);
}

/* Called for the provisional answers of an outgoing call (180 Ringing, ...) */
static void SipCall_ProgressHandler(const struct sip_msg *msg, void *arg)
{
  (void)arg;

  printf("SIP: remote side answered %u %.*s\r\n",
         (unsigned int)msg->scode, (int)msg->reason.l, msg->reason.p);

  /* The other phone rings: let the user hear the ring-back tone */
  if (msg->scode == 180U)
  {
    Audio_PlayTone(AUDIO_TONE_RINGBACK);
  }
}

/* Called when the call is established: the ACK has arrived (incoming call)
 * or the 200 OK has arrived (outgoing call) */
static void SipCall_EstabHandler(const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;
  const struct sa *remote;
  struct sa remote_rtp;
  char addr[64];

  (void)msg;

  call->state = SIP_CALL_ACTIVE;
  Audio_PlayTone(AUDIO_TONE_NONE);

  printf("SIP: call established\r\n");

  /* Address and port where the other side wants to receive the audio */
  remote = sdp_media_raddr(call->media);
  if (remote == NULL)
  {
    SipRtp_Start(call->rtp, NULL);
    return;
  }

  sa_cpy(&remote_rtp, remote);
  sa_set_port(&remote_rtp, sdp_media_rport(call->media));

  if (sa_ntop(&remote_rtp, addr, (int)sizeof(addr)) == 0)
  {
    printf("SIP: remote audio %s port %u\r\n",
           addr, (unsigned int)sdp_media_rport(call->media));
  }

  SipRtp_Start(call->rtp, &remote_rtp);
}

/* Called when the other side ends the call or the call fails */
static void SipCall_CloseHandler(int err, const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;

  Audio_PlayTone(AUDIO_TONE_NONE);

  /* This re version reports a remote BYE or CANCEL with its own codes */
  if (err == E_SIP_SESSION_CLOSED_BYE)
  {
    printf("SIP: call closed (BYE received)\r\n");
  }
  else if (err == E_SIP_SESSION_CLOSED_CANCEL)
  {
    printf("SIP: call closed (CANCEL received)\r\n");
  }
  else if ((msg != NULL) && msg->req)
  {
    printf("SIP: call closed by %.*s\r\n", (int)msg->met.l, msg->met.p);
  }
  else if (msg != NULL)
  {
    printf("SIP: call closed, status %u %.*s\r\n",
           (unsigned int)msg->scode, (int)msg->reason.l, msg->reason.p);
  }
  else
  {
    printf("SIP: call closed, error %d\r\n", err);
  }

  if (g_call == call)
  {
    g_call = NULL;
  }

  mem_deref(call);
}

/* Answer the incoming call: 200 OK with the SDP answer */
static int SipCall_Answer(struct SipCall *call)
{
  struct mbuf *desc = NULL;
  int err;

  /* If the INVITE had no offer, the 200 OK carries ours */
  err = sdp_encode(&desc, call->sdp, !call->got_offer);
  if (err != 0)
  {
    printf("SIP: cannot encode the SDP (error %d)\r\n", err);
    return err;
  }

  Audio_PlayTone(AUDIO_TONE_NONE);

  err = sipsess_answer(call->sess, 200, "OK", desc, "");
  mem_deref(desc);
  if (err != 0)
  {
    printf("SIP: sipsess_answer failed (error %d)\r\n", err);
    return err;
  }

  call->state = SIP_CALL_ACTIVE;
  printf("SIP: call answered, waiting for ACK\r\n");

  return 0;
}

/* Called by the re library for every incoming INVITE that starts a new call */
static void SipCall_ConnHandler(const struct sip_msg *msg, void *arg)
{
  struct SipCall *call;
  int err;

  (void)arg;

  printf("SIP: incoming call\r\n");

  /* Diagnostic: where does the INVITE come from and where would the answer
   * go? If the address is not in the subnet of the board, lwIP has no route
   * (error 118, no route to host). */
  {
    char src_addr[64];
    char via_addr[64];

    if ((sa_ntop(&msg->src, src_addr, (int)sizeof(src_addr)) == 0) &&
        (sa_ntop(&msg->via.addr, via_addr, (int)sizeof(via_addr)) == 0))
    {
      printf("SIP: INVITE source %s:%u, Via %s:%u\r\n",
             src_addr, (unsigned int)sa_port(&msg->src),
             via_addr, (unsigned int)sa_port(&msg->via.addr));
    }
  }

  if (g_call != NULL)
  {
    printf("SIP: busy, rejecting the new call\r\n");
    sip_treply(NULL, g_sip, msg, 486, "Busy Here");
    return;
  }

  call = (struct SipCall *)mem_zalloc(sizeof(*call), SipCall_Destructor);
  if (call == NULL)
  {
    sip_treply(NULL, g_sip, msg, 500, "Server Error");
    return;
  }

  call->state = SIP_CALL_RINGING_IN;

  err = SipCall_Prepare(call);
  if (err != 0)
  {
    goto fail;
  }

  /* Read the offer of the caller, if the INVITE has one */
  if (mbuf_get_left(msg->mb) > 0)
  {
    err = sdp_decode(call->sdp, msg->mb, true);
    if (err != 0)
    {
      printf("SIP: cannot decode the SDP offer (error %d)\r\n", err);
      goto fail;
    }

    call->got_offer = true;
  }

  /* Send 180 Ringing and create the session */
  err = sipsess_accept(&call->sess, g_sess_sock, msg, 180, "Ringing",
                       SIP_CALL_CONTACT_USER, "application/sdp", NULL,
                       NULL, NULL, false,
                       SipCall_OfferHandler, SipCall_AnswerHandler,
                       SipCall_EstabHandler, NULL, NULL,
                       SipCall_CloseHandler, call, "");
  if (err != 0)
  {
    printf("SIP: sipsess_accept failed (error %d)\r\n", err);
    goto fail;
  }

  g_call = call;

#if SIP_CALL_AUTO_ANSWER
  if (SipCall_Answer(call) != 0)
  {
    SipCall_Hangup(call);
  }
#else
  printf("SIP: ringing, press the call button to answer or the hang-up button to reject\r\n");
  Audio_PlayTone(AUDIO_TONE_RING);
#endif

  return;

fail:
  /* If the session exists, the re library has already answered 180; the call
   * is simply released here */
  if (call->sess == NULL)
  {
    sip_treply(NULL, g_sip, msg, 500, "Server Error");
  }
  mem_deref(call);
}

/* Dial SIP_CALL_TARGET_URI */
static void SipCall_StartOutgoing(void)
{
  struct SipCall *call;
  struct mbuf *desc = NULL;
  char from_uri[64];
  int err;

  call = (struct SipCall *)mem_zalloc(sizeof(*call), SipCall_Destructor);
  if (call == NULL)
  {
    printf("SIP: no memory for a new call\r\n");
    return;
  }

  call->state = SIP_CALL_DIALING;

  err = SipCall_Prepare(call);
  if (err != 0)
  {
    goto fail;
  }

  /* The INVITE carries our SDP offer */
  err = sdp_encode(&desc, call->sdp, true);
  if (err != 0)
  {
    printf("SIP: cannot encode the SDP (error %d)\r\n", err);
    goto fail;
  }

  (void)snprintf(from_uri, sizeof(from_uri), "sip:%s@%s",
                 SIP_CALL_CONTACT_USER, ip4addr_ntoa(netif_ip4_addr(&gnetif)));

  err = sipsess_connect(&call->sess, g_sess_sock, SIP_CALL_TARGET_URI,
                        SIP_CALL_CONTACT_USER, from_uri, SIP_CALL_CONTACT_USER,
                        NULL, 0, "application/sdp", desc,
                        NULL, NULL, false,
                        SipCall_OfferHandler, SipCall_AnswerHandler,
                        SipCall_ProgressHandler, SipCall_EstabHandler,
                        NULL, NULL, SipCall_CloseHandler, call, "");
  mem_deref(desc);
  if (err != 0)
  {
    printf("SIP: sipsess_connect failed (error %d)\r\n", err);
    goto fail;
  }

  g_call = call;
  printf("SIP: calling %s\r\n", SIP_CALL_TARGET_URI);

  return;

fail:
  mem_deref(call);
}

/* End the call from our side and release it */
static void SipCall_Hangup(struct SipCall *call)
{
  int err;

  Audio_PlayTone(AUDIO_TONE_NONE);

  if (call->state == SIP_CALL_RINGING_IN)
  {
    printf("SIP: rejecting the call\r\n");
    /* In this re version the text after the status line is only what we pass
     * here, so it must end the header block itself: Content-Length and the
     * empty line */
    err = sipsess_reject(call->sess, 603, "Decline",
                         "Content-Length: 0\r\n\r\n");
    printf("SIP: sipsess_reject returned %d\r\n", err);
  }
  else if (call->state == SIP_CALL_DIALING)
  {
    printf("SIP: cancelling the call\r\n");
  }
  else
  {
    printf("SIP: ending the call\r\n");
  }

  /* Releasing the session sends BYE for an established call and CANCEL for a
   * call that is still dialing */
  call->sess = (struct sipsess *)mem_deref(call->sess);

  if (g_call == call)
  {
    g_call = NULL;
  }

  mem_deref(call);
}

static void SipCall_HandleCommand(SipCallCmd_t cmd)
{
  printf("DBG command %d received in the re thread\r\n", (int)cmd);

  if (cmd == SIP_CALL_CMD_CALL_OR_ANSWER)
  {
    if (g_call == NULL)
    {
      SipCall_StartOutgoing();
    }
    else if (g_call->state == SIP_CALL_RINGING_IN)
    {
      if (SipCall_Answer(g_call) != 0)
      {
        SipCall_Hangup(g_call);
      }
    }
    else
    {
      printf("SIP: a call is already running\r\n");
    }
  }
  else if (cmd == SIP_CALL_CMD_HANGUP)
  {
    if (g_call != NULL)
    {
      SipCall_Hangup(g_call);
    }
    else
    {
      printf("SIP: there is no call to end\r\n");
    }
  }
  else
  {
    /* unknown command: ignore */
  }
}

/* Public functions ----------------------------------------------------------*/
void SipCall_PostCommandFromISR(SipCallCmd_t cmd)
{
  BaseType_t woken = pdFALSE;

  if (g_cmdQueue != NULL)
  {
    (void)xQueueSendFromISR(g_cmdQueue, &cmd, &woken);
  }

  portYIELD_FROM_ISR(woken);
}

void SipCall_Poll(void)
{
  SipCallCmd_t cmd;

  /* Commands of the buttons */
  if (g_cmdQueue != NULL)
  {
    while (xQueueReceive(g_cmdQueue, &cmd, 0U) == pdTRUE)
    {
      SipCall_HandleCommand(cmd);
    }
  }

  /* Microphone audio of the running call */
  SipRtp_Poll((g_call != NULL) ? g_call->rtp : NULL);
}

int SipCall_Init(struct sip *sip, const struct sa *laddr)
{
  g_sip = sip;
  sa_cpy(&g_laddr, laddr);

  g_cmdQueue = xQueueCreate(SIP_CALL_CMD_QUEUE_LEN, sizeof(SipCallCmd_t));
  if (g_cmdQueue == NULL)
  {
    return ENOMEM;
  }

  return sipsess_listen(&g_sess_sock, sip, SIP_CALL_HASH_SIZE,
                        SipCall_ConnHandler, NULL);
}
