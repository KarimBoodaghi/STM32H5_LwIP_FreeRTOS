#ifndef SIP_CALL_H
#define SIP_CALL_H

#include <re.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Register the SIP session layer: every incoming INVITE is answered
 * automatically with 180 Ringing followed by 200 OK and an SDP answer
 * (G.711 PCMU). The audio itself is handled by sip_rtp.c.
 *
 * Call it once, after the UDP transport has been added to the sip stack.
 * laddr is the local address that is written into the SDP.
 * Returns 0 on success, otherwise an error code. */
int SipCall_Init(struct sip *sip, const struct sa *laddr);

/* Call it often from the re main loop: it sends the microphone audio of
 * the running call (or throws the microphone frames away if there is no call) */
void SipCall_Poll(void);

#ifdef __cplusplus
}
#endif

#endif /* SIP_CALL_H */
