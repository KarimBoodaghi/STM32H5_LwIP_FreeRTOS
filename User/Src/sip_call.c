/**
  ******************************************************************************
  * @file    sip_call.c
  * @brief   Incoming call handling built on the re sipsess and sdp modules.
  *
  * Flow of one call:
  *   INVITE  ->  180 Ringing, 200 OK with the SDP answer
  *   ACK     ->  "call established", the RTP audio starts (sip_rtp.c)
  *   BYE     ->  200 OK is sent by the re library, "call closed" is printed
  *
  * Only one call at a time is supported; a second INVITE gets 486 Busy Here.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "sip_call.h"
#include "sip_rtp.h"
#include <stdio.h>
#include <string.h>

/* #DEBUG Linkup status in SIP BEGIN */
#include "lwip_app.h"
#include "lwip/netif.h"
/* #DEBUG Linkup status in SIP END */
/* Private define ------------------------------------------------------------*/
/* First value written into the SDP; replaced by the port of the real RTP socket */
#define SIP_CALL_RTP_PORT       (10000U)

#define SIP_CALL_PTIME_MS       (20U)
#define SIP_CALL_HASH_SIZE      (32)

/* User part of the Contact header */
#define SIP_CALL_CONTACT_USER   "board"

/* Private typedef -----------------------------------------------------------*/
struct SipCall
{
  struct sipsess *sess;       /* SIP session (dialog and transactions) */
  struct sip_rtp *rtp;        /* RTP socket of the call (sip_rtp.c) */
  struct sdp_session *sdp;    /* SDP session; owns the media object below */
  struct sdp_media *media;    /* the single audio media line */
  bool got_offer;             /* true if the INVITE carried an SDP offer */
};

/* Private variables ---------------------------------------------------------*/
static struct sip *g_sip = NULL;
static struct sipsess_sock *g_sess_sock = NULL;
static struct sa g_laddr;
static struct SipCall *g_call = NULL;

/* Private function prototypes -----------------------------------------------*/
static void SipCall_Destructor(void *arg);
static int  SipCall_AddMedia(struct SipCall *call);
static void SipCall_ConnHandler(const struct sip_msg *msg, void *arg);
static int  SipCall_OfferHandler(struct mbuf **descp, const struct sip_msg *msg, void *arg);
static int  SipCall_AnswerHandler(const struct sip_msg *msg, void *arg);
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

/* Describe what this phone can receive: one audio line with G.711 */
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

/* Called when an SDP answer arrives (for example in the ACK of an INVITE
 * that had no offer) */
static int SipCall_AnswerHandler(const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;

  return sdp_decode(call->sdp, msg->mb, false);
}

/* Called when the ACK has arrived: the call is now established */
static void SipCall_EstabHandler(const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;
  const struct sa *remote;
  struct sa remote_rtp;
  char addr[64];

  (void)msg;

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

/* Called when the call ends: BYE received, CANCEL, or a failure */
static void SipCall_CloseHandler(int err, const struct sip_msg *msg, void *arg)
{
  struct SipCall *call = (struct SipCall *)arg;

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

/* Called by the re library for every incoming INVITE that starts a new call */
static void SipCall_ConnHandler(const struct sip_msg *msg, void *arg)
{
  struct SipCall *call;
  struct mbuf *desc = NULL;
  int err;

  (void)arg;

  printf("SIP: incoming call\r\n");

  /* #DEBUG Linkup status in SIP BEGIN */
  {
    char src_addr[64];
    char via_addr[64];

    if ((sa_ntop(&msg->src, src_addr, (int)sizeof(src_addr)) == 0) &&
        (sa_ntop(&msg->via.addr, via_addr, (int)sizeof(via_addr)) == 0))
    {
      printf("SIP: INVITE source %s:%u, Via %s:%u, netif up %d link %d\r\n",
             src_addr, (unsigned int)sa_port(&msg->src),
             via_addr, (unsigned int)sa_port(&msg->via.addr),
             (int)netif_is_up(&gnetif), (int)netif_is_link_up(&gnetif));
    }
  }
  /* #DEBUG Linkup status in SIP  END */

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

  err = SipCall_AddMedia(call);
  if (err != 0)
  {
    printf("SIP: cannot create the SDP session (error %d)\r\n", err);
    goto fail;
  }

  /* Open the RTP socket and tell the SDP which port it uses */
  err = SipRtp_Alloc(&call->rtp, &g_laddr);
  if (err != 0)
  {
    printf("SIP: cannot open the RTP socket (error %d)\r\n", err);
    goto fail;
  }

  sdp_media_set_lport(call->media, SipRtp_Port(call->rtp));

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

  /* Answer at once: 200 OK with the SDP answer (or offer, if there was none) */
  err = sdp_encode(&desc, call->sdp, !call->got_offer);
  if (err != 0)
  {
    printf("SIP: cannot encode the SDP (error %d)\r\n", err);
    goto fail;
  }

  err = sipsess_answer(call->sess, 200, "OK", desc, "");
  mem_deref(desc);
  if (err != 0)
  {
    printf("SIP: sipsess_answer failed (error %d)\r\n", err);
    goto fail;
  }

  g_call = call;
  printf("SIP: call answered, waiting for ACK\r\n");
  return;

fail:
  /* If the session exists, the re library has already answered 180 and the
   * session close handler would also run; the call is simply released here. */
  if (call->sess == NULL)
  {
    sip_treply(NULL, g_sip, msg, 500, "Server Error");
  }
  mem_deref(call);
}

/* Public functions ----------------------------------------------------------*/
void SipCall_Poll(void)
{
  SipRtp_Poll((g_call != NULL) ? g_call->rtp : NULL);
}

int SipCall_Init(struct sip *sip, const struct sa *laddr)
{
  g_sip = sip;
  sa_cpy(&g_laddr, laddr);

  return sipsess_listen(&g_sess_sock, sip, SIP_CALL_HASH_SIZE,
                        SipCall_ConnHandler, NULL);
}
