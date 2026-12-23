/**
  ******************************************************************************
  * @file    buttons.c
  * @brief   Call button (BTN_CALL) and hang-up button (BTN_HANGUP).
  *          The interrupt of each button gives a command to the call handling
  *          through a FreeRTOS queue. Presses closer together than the
  *          debounce time are ignored.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "buttons.h"
#include "main.h"
#include "sip_call.h"
#include "FreeRTOS.h"
#include "task.h"

/* Private define ------------------------------------------------------------*/
#define BUTTON_DEBOUNCE_MS      (200U)

/* Private variables ---------------------------------------------------------*/
static TickType_t s_lastCall = 0U;
static TickType_t s_lastHangup = 0U;

/* Private functions ---------------------------------------------------------*/
static void Buttons_Handle(uint16_t pin)
{
  const TickType_t now = xTaskGetTickCountFromISR();

  if (pin == BTN_CALL_Pin)
  {
    if ((TickType_t)(now - s_lastCall) >= pdMS_TO_TICKS(BUTTON_DEBOUNCE_MS))
    {
    	printf("Call\r\n");
      s_lastCall = now;
      SipCall_PostCommandFromISR(SIP_CALL_CMD_CALL_OR_ANSWER);
    }
  }
  else if (pin == BTN_HANGUP_Pin)
  {
    if ((TickType_t)(now - s_lastHangup) >= pdMS_TO_TICKS(BUTTON_DEBOUNCE_MS))
    {
      printf("Reject\r\n");
      s_lastHangup = now;
      SipCall_PostCommandFromISR(SIP_CALL_CMD_HANGUP);
    }
  }
  else
  {
    /* another pin: not ours */
  }
}

/* The HAL calls one of these two, depending on the edge that CubeMX selected
 * for the pin (press = falling edge if the button connects the pin to ground) */
void HAL_GPIO_EXTI_Falling_Callback(uint16_t GPIO_Pin)
{
  Buttons_Handle(GPIO_Pin);
}

void HAL_GPIO_EXTI_Rising_Callback(uint16_t GPIO_Pin)
{
  Buttons_Handle(GPIO_Pin);
}
