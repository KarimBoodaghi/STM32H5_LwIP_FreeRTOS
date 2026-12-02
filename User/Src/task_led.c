#include "task_led.h"
#include "FreeRTOS.h"
#include "task.h"
#include "main.h"

/* Stack size is in words (4 bytes each), not in bytes */
#define TASK_LED_STACK_WORDS    128
#define TASK_LED_PRIORITY       (tskIDLE_PRIORITY + 1)

static void TaskLed_Entry(void *argument)
{
	(void)argument;

	for (;;)
	{
		HAL_GPIO_TogglePin(LED_R_GPIO_Port, LED_R_Pin);
		vTaskDelay(pdMS_TO_TICKS(500));
	}
}

void TaskLed_Init(void)
{
	BaseType_t result;

	result = xTaskCreate(TaskLed_Entry,
			"led",
			TASK_LED_STACK_WORDS,
			NULL,
			TASK_LED_PRIORITY,
			NULL);

	configASSERT(result == pdPASS);
}
