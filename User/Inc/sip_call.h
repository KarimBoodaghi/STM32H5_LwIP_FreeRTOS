#ifndef SIP_CALL_H
#define SIP_CALL_H

#include <re.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Register the SIP session layer: every incoming INVITE is answered
 * automatically with 180 Ringing followed by 200 OK and an SDP answer
 * (G.711 PCMU and PCMA). No audio is exchanged yet.
 *
 * Call it once, after the UDP transport has been added to the sip stack.
 * laddr is the local address that is written into the SDP.
 * Returns 0 on success, otherwise an error code. */
int SipCall_Init(struct sip *sip, const struct sa *laddr);

#ifdef __cplusplus
}
#endif

#endif /* SIP_CALL_H */
