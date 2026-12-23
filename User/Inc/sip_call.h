#ifndef SIP_CALL_H
#define SIP_CALL_H

#include <re.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Commands that the buttons give to the call handling */
typedef enum
{
  SIP_CALL_CMD_CALL_OR_ANSWER = 1,   /* call button: dial, or answer a ringing call */
  SIP_CALL_CMD_HANGUP = 2            /* hang-up button: end, cancel or reject a call */
} SipCallCmd_t;

/* Register the SIP session layer. An incoming INVITE makes the board ring
 * (or answers at once, see SIP_CALL_AUTO_ANSWER in sip_call.c), the call
 * button dials SIP_CALL_TARGET_URI. The audio itself is handled by sip_rtp.c.
 *
 * Call it once, after the UDP transport has been added to the sip stack.
 * laddr is the local address that is written into the SDP.
 * Returns 0 on success, otherwise an error code. */
int SipCall_Init(struct sip *sip, const struct sa *laddr);

/* Give a command to the call handling. It may be called from an interrupt
 * (the interrupt priority must allow FreeRTOS calls). The command is carried
 * out later in the re thread. */
void SipCall_PostCommandFromISR(SipCallCmd_t cmd);

/* Call it often from the re main loop: it carries out the commands of the
 * buttons and sends the microphone audio of the running call (or throws the
 * microphone frames away if there is no call) */
void SipCall_Poll(void);

#ifdef __cplusplus
}
#endif

#endif /* SIP_CALL_H */
