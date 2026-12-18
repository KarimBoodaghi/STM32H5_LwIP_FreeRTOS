#ifndef SIP_RTP_H
#define SIP_RTP_H

#include <re.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One RTP socket of a call. Release it with mem_deref(). */
struct sip_rtp;

/* Open an RTP socket on a free even UDP port between 10000 and 10100.
 * laddr is the local address of the board. Returns 0 on success. */
int SipRtp_Alloc(struct sip_rtp **rtpp, const struct sa *laddr);

/* The UDP port that was opened; it must be written into the SDP */
uint16_t SipRtp_Port(const struct sip_rtp *rtp);

/* Start the call audio. Call it when the call is established.
 *  - prints one statistics line per second on the UART
 *  - clears the old microphone and speaker audio
 *  - from now on SipRtp_Poll() sends the microphone to remote, which holds
 *    the address and the port from the SDP of the other side
 * The received packets are played on the speaker all the time. */
void SipRtp_Start(struct sip_rtp *rtp, const struct sa *remote);

/* Move the microphone frames into RTP packets (G.711 PCMU, 160 bytes each).
 * Call it often (the re main loop does it) from the re thread. rtp may be
 * NULL when no call is running: the microphone frames are then discarded. */
void SipRtp_Poll(struct sip_rtp *rtp);

#ifdef __cplusplus
}
#endif

#endif /* SIP_RTP_H */
