/**
  ******************************************************************************
  * @file    sip_rtp.c
  * @brief   RTP of one call.
  *          Receive side (stage 7a): counts the received packets.
  *          Send side (stage 7b): sends a G.711 PCMU packet every 20 ms.
  *          Everything runs inside the re main loop, so no locking is needed.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "sip_rtp.h"
#include "g711.h"
#include <stdio.h>
#include <string.h>

/* Private define ------------------------------------------------------------*/
#define SIP_RTP_PORT_MIN          (10000U)
#define SIP_RTP_PORT_MAX          (10100U)
#define SIP_RTP_STATS_PERIOD_MS   (1000U)

/* One RTP packet: 20 ms of G.711 at 8000 samples per second */
#define SIP_RTP_FRAME_MS          (20U)
#define SIP_RTP_FRAME_SAMPLES     (160U)
#define SIP_RTP_PT_PCMU           (0U)

/* Most packets that are sent in one timer call to catch up after a delay */
#define SIP_RTP_MAX_BURST         (3U)

/* 1: the packets carry a 1 kHz tone, 0: they carry silence */
#define SIP_RTP_TONE_ENABLED      (1)

/* Private typedef -----------------------------------------------------------*/
struct sip_rtp
{
  struct rtp_sock *rtp;       /* the re RTP socket */
  struct tmr tmr;             /* statistics timer */
  struct tmr send_tmr;        /* 20 ms send timer */

  struct sa remote;           /* where the packets are sent (address and port) */
  uint64_t next_send;         /* time of the next packet in ms (tmr_jiffies) */
  uint32_t ts;                /* RTP timestamp, 8000 Hz units */
  bool first;                 /* the first packet gets the marker bit */
  uint8_t frame[SIP_RTP_FRAME_SAMPLES];   /* the payload that is sent */

  uint32_t total_packets;     /* received since the socket opened */
  uint32_t second_packets;    /* received in the current second */
  uint32_t second_bytes;      /* payload bytes received in the current second */
  uint32_t gaps;              /* number of times the sequence number jumped */
  uint16_t last_seq;
  uint8_t  last_pt;

  uint32_t total_tx;          /* sent since the call started */
  uint32_t second_tx;         /* sent in the current second */
  uint32_t tx_errors;         /* rtp_send() failures */
};

/* Private function prototypes -----------------------------------------------*/
static void SipRtp_Destructor(void *arg);
static void SipRtp_BuildFrame(uint8_t *frame);
static void SipRtp_RecvHandler(const struct sa *src, const struct rtp_header *hdr,
                               struct mbuf *mb, void *arg);
static void SipRtp_StatsTimerHandler(void *arg);
static void SipRtp_SendFrame(struct sip_rtp *r);
static void SipRtp_SendTimerHandler(void *arg);

/* Private functions ---------------------------------------------------------*/
static void SipRtp_Destructor(void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;

  tmr_cancel(&r->send_tmr);
  tmr_cancel(&r->tmr);
  mem_deref(r->rtp);
}

/* Fill one frame (160 samples) with a 1 kHz tone, or with silence.
 * At 8000 samples per second one period of 1 kHz is exactly 8 samples and
 * 160 is a multiple of 8, so the same frame can be repeated without clicks. */
static void SipRtp_BuildFrame(uint8_t *frame)
{
  static const int16_t period[8] = { 0, 5657, 8000, 5657, 0, -5657, -8000, -5657 };
  size_t i;

  for (i = 0U; i < SIP_RTP_FRAME_SAMPLES; i++)
  {
#if SIP_RTP_TONE_ENABLED
    frame[i] = G711_LinearToUlaw(period[i % 8U]);
#else
    frame[i] = G711_LinearToUlaw(0);
#endif
  }
}

/* Called by the re library for every RTP packet that arrives */
static void SipRtp_RecvHandler(const struct sa *src, const struct rtp_header *hdr,
                               struct mbuf *mb, void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;

  (void)src;

  /* The next packet should have the sequence number of the last one plus one */
  if ((r->total_packets > 0U) && ((uint16_t)(hdr->seq - r->last_seq) != 1U))
  {
    r->gaps++;
  }

  r->total_packets++;
  r->second_packets++;
  r->second_bytes += (uint32_t)mbuf_get_left(mb);
  r->last_seq = hdr->seq;
  r->last_pt = hdr->pt;
}

/* Print one statistics line per second and restart the timer */
static void SipRtp_StatsTimerHandler(void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;

  printf("RTP rx %lu pkt/s (total %lu, gaps %lu, pt %u, seq %u) | tx %lu pkt/s (total %lu, errors %lu)\r\n",
         (unsigned long)r->second_packets,
         (unsigned long)r->total_packets,
         (unsigned long)r->gaps,
         (unsigned int)r->last_pt,
         (unsigned int)r->last_seq,
         (unsigned long)r->second_tx,
         (unsigned long)r->total_tx,
         (unsigned long)r->tx_errors);

  r->second_packets = 0U;
  r->second_bytes = 0U;
  r->second_tx = 0U;

  tmr_start(&r->tmr, SIP_RTP_STATS_PERIOD_MS, SipRtp_StatsTimerHandler, r);
}

/* Send one RTP packet with the 160 bytes of r->frame */
static void SipRtp_SendFrame(struct sip_rtp *r)
{
  struct mbuf *mb;
  int err;

  mb = mbuf_alloc(RTP_HEADER_SIZE + SIP_RTP_FRAME_SAMPLES);
  if (mb == NULL)
  {
    r->tx_errors++;
    return;
  }

  /* rtp_send() needs RTP_HEADER_SIZE free bytes in front of the payload */
  mbuf_set_pos(mb, RTP_HEADER_SIZE);
  err = mbuf_write_mem(mb, r->frame, SIP_RTP_FRAME_SAMPLES);
  if (err == 0)
  {
    mbuf_set_pos(mb, RTP_HEADER_SIZE);
    err = rtp_send(r->rtp, &r->remote, r->first, SIP_RTP_PT_PCMU, r->ts, mb);
  }

  mem_deref(mb);

  if (err == 0)
  {
    r->total_tx++;
    r->second_tx++;
  }
  else
  {
    r->tx_errors++;
  }

  r->first = false;
  r->ts += SIP_RTP_FRAME_SAMPLES;
}

/* Called every 20 ms. The time of each packet is computed from the start,
 * so a late timer call does not make the stream slower: the missed
 * packets are sent at once (at most SIP_RTP_MAX_BURST). */
static void SipRtp_SendTimerHandler(void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;
  const uint64_t now = tmr_jiffies();
  unsigned int burst = 0U;

  while ((now >= r->next_send) && (burst < SIP_RTP_MAX_BURST))
  {
    SipRtp_SendFrame(r);
    r->next_send += SIP_RTP_FRAME_MS;
    burst++;
  }

  /* Far behind: forget the missed packets and start again from now */
  if (now >= r->next_send)
  {
    r->next_send = now + SIP_RTP_FRAME_MS;
  }

  tmr_start(&r->send_tmr, r->next_send - now, SipRtp_SendTimerHandler, r);
}

/* Public functions ----------------------------------------------------------*/
int SipRtp_Alloc(struct sip_rtp **rtpp, const struct sa *laddr)
{
  struct sip_rtp *r;
  int err;

  if ((rtpp == NULL) || (laddr == NULL))
  {
    return EINVAL;
  }

  r = (struct sip_rtp *)mem_zalloc(sizeof(*r), SipRtp_Destructor);
  if (r == NULL)
  {
    return ENOMEM;
  }

  tmr_init(&r->tmr);
  tmr_init(&r->send_tmr);
  SipRtp_BuildFrame(r->frame);

  /* No RTCP for now (enable_rtcp = false) */
  err = rtp_listen(&r->rtp, IPPROTO_UDP, laddr,
                   SIP_RTP_PORT_MIN, SIP_RTP_PORT_MAX, false,
                   SipRtp_RecvHandler, NULL, r);
  if (err != 0)
  {
    mem_deref(r);
    return err;
  }

  printf("RTP: listening on UDP port %u\r\n",
         (unsigned int)SipRtp_Port(r));

  *rtpp = r;

  return 0;
}

uint16_t SipRtp_Port(const struct sip_rtp *rtp)
{
  if ((rtp == NULL) || (rtp->rtp == NULL))
  {
    return 0U;
  }

  return sa_port(rtp_local(rtp->rtp));
}

void SipRtp_Start(struct sip_rtp *rtp, const struct sa *remote)
{
  if (rtp == NULL)
  {
    return;
  }

  tmr_start(&rtp->tmr, SIP_RTP_STATS_PERIOD_MS, SipRtp_StatsTimerHandler, rtp);

  if (remote == NULL)
  {
    printf("RTP: no remote address, not sending\r\n");
    return;
  }

  sa_cpy(&rtp->remote, remote);
  rtp->first = true;
  rtp->ts = (uint32_t)tmr_jiffies() * 8U;
  rtp->next_send = tmr_jiffies() + SIP_RTP_FRAME_MS;

  tmr_start(&rtp->send_tmr, SIP_RTP_FRAME_MS, SipRtp_SendTimerHandler, rtp);
}
