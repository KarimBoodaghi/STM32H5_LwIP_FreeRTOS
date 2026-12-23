#ifndef BUTTONS_H
#define BUTTONS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The two buttons need no init function: CubeMX configures the pins as
 * EXTI inputs (labels BTN_CALL and BTN_HANGUP) and the HAL calls the
 * callbacks in buttons.c. Each press becomes a command for the call
 * handling (see sip_call.h). */

#ifdef __cplusplus
}
#endif

#endif /* BUTTONS_H */
