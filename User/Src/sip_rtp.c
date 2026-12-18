/**
  ******************************************************************************
  * @file    sip_rtp.c
  * @brief   RTP of one call, connected to the audio hardware (stage 8c).
  *
  *   microphone -> Audio_ReadFrame() -> G.711 PCMU -> RTP packet -> network
  *   network -> RTP packet -> G.711 PCMU -> Audio_WriteFrame() -> speaker
  *
  * Everything runs inside the re main loop (one thread), so no locking is
  * needed. The microphone frames are fetched by SipRtp_Poll(), which the
  * re main loop calls many times per second.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "sip_rtp.h"
#include "audio_i2s.h"
#include "g711.h"
#include <stdio.h>
#include <string.h>

/* Private define ------------------------------------------------------------*/
#define SIP_RTP_PORT_MIN          (10000U)
#define SIP_RTP_PORT_MAX          (10100U)
#define SIP_RTP_STATS_PERIOD_MS   (1000U)

/* G.711 PCMU, 8000 samples per second, one packet = one audio frame (20 ms) */
#define SIP_RTP_PT_PCMU           (0U)

/* Private typedef -----------------------------------------------------------*/
struct sip_rtp
{
  struct rtp_sock *rtp;       /* the re RTP socket */
  struct tmr tmr;             /* statistics timer */

  struct sa remote;           /* where the packets are sent (address and port) */
  bool active;                /* true from SipRtp_Start() on */
  uint32_t ts;                /* RTP timestamp, 8000 Hz units */
  bool first;                 /* the first packet gets the marker bit */

  int16_t rx_pcm[AUDIO_FRAME_SAMPLES];   /* decoded samples of the speaker frame */
  uint32_t rx_fill;                      /* how many of them are filled */

  uint32_t total_packets;     /* received since the socket opened */
  uint32_t second_packets;    /* received in the current second */
  uint32_t gaps;              /* number of times the sequence number jumped */
  uint32_t bad_pt;            /* received packets with another payload type */
  uint32_t rx_dropped;        /* speaker frames dropped: playback buffer full */
  uint16_t last_seq;
  uint8_t  last_pt;

  uint32_t total_tx;          /* sent since the call started */
  uint32_t second_tx;         /* sent in the current second */
  uint32_t tx_errors;         /* rtp_send() failures */
};

/* Private function prototypes -----------------------------------------------*/
static void SipRtp_Destructor(void *arg);
static void SipRtp_RecvHandler(const struct sa *src, const struct rtp_header *hdr,
                               struct mbuf *mb, void *arg);
static void SipRtp_StatsTimerHandler(void *arg);
static void SipRtp_SendFrame(struct sip_rtp *r, const uint8_t *payload);

/* Private functions ---------------------------------------------------------*/
static void SipRtp_Destructor(void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;

  tmr_cancel(&r->tmr);
  mem_deref(r->rtp);
}

/* Called by the re library for every RTP packet that arrives:
 * decode the G.711 bytes and hand them to the speaker, frame by frame */
static void SipRtp_RecvHandler(const struct sa *src, const struct rtp_header *hdr,
                               struct mbuf *mb, void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;
  const uint8_t *data;
  size_t left;
  size_t take;

  (void)src;

  /* The next packet should have the sequence number of the last one plus one */
  if ((r->total_packets > 0U) && ((uint16_t)(hdr->seq - r->last_seq) != 1U))
  {
    r->gaps++;
  }

  r->total_packets++;
  r->second_packets++;
  r->last_seq = hdr->seq;
  r->last_pt = hdr->pt;

  if (hdr->pt != SIP_RTP_PT_PCMU)
  {
    r->bad_pt++;
    return;
  }

  data = mbuf_buf(mb);
  left = mbuf_get_left(mb);

  /* A packet may hold more or less than 20 ms, so the samples are collected
   * until a whole speaker frame is complete */
  while (left > 0U)
  {
    take = AUDIO_FRAME_SAMPLES - r->rx_fill;
    if (take > left)
    {
      take = left;
    }

    G711_DecodeUlaw(data, &r->rx_pcm[r->rx_fill], take);
    r->rx_fill += (uint32_t)take;
    data += take;
    left -= take;

    if (r->rx_fill == AUDIO_FRAME_SAMPLES)
    {
      if (!Audio_WriteFrame(r->rx_pcm))
      {
        r->rx_dropped++;
      }

      r->rx_fill = 0U;
    }
  }
}

/* Print one statistics line per second and restart the timer */
static void SipRtp_StatsTimerHandler(void *arg)
{
  struct sip_rtp *r = (struct sip_rtp *)arg;
  AudioStats_t audio;

  Audio_GetStats(&audio);

  printf("RTP rx %lu pkt/s (total %lu, gaps %lu, pt %u, bad pt %lu, dropped %lu) | "
         "tx %lu pkt/s (errors %lu) | audio: underruns %lu, overruns %lu, buffered %lu\r\n",
         (unsigned long)r->second_packets,
         (unsigned long)r->total_packets,
         (unsigned long)r->gaps,
         (unsigned int)r->last_pt,
         (unsigned long)r->bad_pt,
         (unsigned long)r->rx_dropped,
         (unsigned long)r->second_tx,
         (unsigned long)r->tx_errors,
         (unsigned long)audio.playback_underruns,
         (unsigned long)audio.capture_overruns,
         (unsigned long)audio.playback_level);

  r->second_packets = 0U;
  r->second_tx = 0U;

  tmr_start(&r->tmr, SIP_RTP_STATS_PERIOD_MS, SipRtp_StatsTimerHandler, r);
}

/* Send one RTP packet with 160 G.711 bytes (20 ms) */
static void SipRtp_SendFrame(struct sip_rtp *r, const uint8_t *payload)
{
  struct mbuf *mb;
  int err;

  mb = mbuf_alloc(RTP_HEADER_SIZE + AUDIO_FRAME_SAMPLES);
  if (mb == NULL)
  {
    r->tx_errors++;
    return;
  }

  /* rtp_send() needs RTP_HEADER_SIZE free bytes in front of the payload */
  mbuf_set_pos(mb, RTP_HEADER_SIZE);
  err = mbuf_write_mem(mb, payload, AUDIO_FRAME_SAMPLES);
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
  r->ts += AUDIO_FRAME_SAMPLES;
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

  /* Start from a clean state: no old microphone or speaker frames and
   * counters that belong to this call only */
  Audio_Flush();
  Audio_ClearStats();

  rtp->active = true;
}

void SipRtp_Poll(struct sip_rtp *rtp)
{
  int16_t pcm[AUDIO_FRAME_SAMPLES];
  uint8_t ulaw[AUDIO_FRAME_SAMPLES];

  while (Audio_ReadFrame(pcm, 0U))
  {
    /* Without a running call the microphone frames are simply thrown away,
     * so the capture buffer never stays full */
    if ((rtp != NULL) && rtp->active)
    {
      G711_EncodeUlaw(pcm, ulaw, AUDIO_FRAME_SAMPLES);
      SipRtp_SendFrame(rtp, ulaw);
    }
  }
}
