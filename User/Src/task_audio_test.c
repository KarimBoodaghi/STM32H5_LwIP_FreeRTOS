/**
  ******************************************************************************
  * @file    task_audio_test.c
  * @brief   Test of the audio path (stage 8a and 8b):
  *            mode 0: the speaker plays a 1 kHz tone while the microphone is
  *                    captured at the same time (full duplex test)
  *            mode 1: loopback, the microphone is played by the speaker
  *          This thread is only a test; stage 8c connects the audio to RTP.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "task_audio_test.h"
#include "audio_i2s.h"
#include "tlv320aic3120.h"
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <stdlib.h>

/* Private define ------------------------------------------------------------*/
/* 0: 1 kHz tone to the speaker, 1: microphone to the speaker (loopback) */
#define AUDIO_TEST_LOOPBACK         (1)

/* Stack size is in words (4 bytes each), because the native FreeRTOS API is used */
#define TASK_AUDIO_TEST_STACK_WORDS (1024U)
#define TASK_AUDIO_TEST_PRIORITY    (24U)

/* Print the statistics after this many frames (50 frames = 1 second) */
#define STATS_EVERY_FRAMES          (50U)

/* Private variables ---------------------------------------------------------*/
static int16_t s_tone[AUDIO_FRAME_SAMPLES];
static int16_t s_frame[AUDIO_FRAME_SAMPLES];

/* Private function prototypes -----------------------------------------------*/
static void TaskAudioTest_Entry(void *argument);
static void TaskAudioTest_BuildTone(void);
static void TaskAudioTest_Fail(const char *what);

/* Private functions ---------------------------------------------------------*/

/* One period of 1 kHz is exactly 8 samples at 8000 samples per second, and 160
 * is a multiple of 8, so the same frame can be repeated without clicks. */
static void TaskAudioTest_BuildTone(void)
{
  static const int16_t period[8] = { 0, 5657, 8000, 5657, 0, -5657, -8000, -5657 };
  uint32_t i;

  for (i = 0U; i < AUDIO_FRAME_SAMPLES; i++)
  {
    s_tone[i] = period[i % 8U];
  }
}

static void TaskAudioTest_Fail(const char *what)
{
  printf("AUDIO: %s failed\r\n", what);
  vTaskDelete(NULL);

  for (;;)
  {
  }
}

static void TaskAudioTest_Entry(void *argument)
{
  AudioStats_t stats;
  uint32_t frames = 0U;
  int peak;
  int peak_max = 0;
  uint32_t i;

  (void)argument;

  TaskAudioTest_BuildTone();

  if (Audio_Init() != 0)
  {
    TaskAudioTest_Fail("Audio_Init");
  }

  /* The clocks (MCLK, BCLK, WCLK) start here; the codec needs them */
  if (Audio_Start() != 0)
  {
    TaskAudioTest_Fail("Audio_Start");
  }

  vTaskDelay(pdMS_TO_TICKS(20));

  if (Tlv320_Init() != 0)
  {
    TaskAudioTest_Fail("Tlv320_Init");
  }

  /* The counters of the time before and during the codec setup are not interesting */
  Audio_ClearStats();

  printf("AUDIO: running, mode %s\r\n", AUDIO_TEST_LOOPBACK ? "loopback" : "1 kHz tone");

  for (;;)
  {
    /* The microphone frames arrive every 20 ms from the codec clock, so this
     * wait also sets the pace of the speaker frames below */
    if (!Audio_ReadFrame(s_frame, pdMS_TO_TICKS(200)))
    {
      printf("AUDIO: no microphone frames\r\n");
      continue;
    }

    /* Loudest sample of this frame (shows that the microphone works) */
    peak = 0;
    for (i = 0U; i < AUDIO_FRAME_SAMPLES; i++)
    {
      int a = abs((int)s_frame[i]);

      if (a > peak)
      {
        peak = a;
      }
    }

    if (peak > peak_max)
    {
      peak_max = peak;
    }

#if AUDIO_TEST_LOOPBACK
    (void)Audio_WriteFrame(s_frame);
#else
    (void)Audio_WriteFrame(s_tone);
#endif

    frames++;
    if ((frames % STATS_EVERY_FRAMES) == 0U)
    {
      Audio_GetStats(&stats);

      printf("AUDIO: mic peak %d, captured %lu (overruns %lu), played %lu (underruns %lu), buffered %lu\r\n",
             peak_max,
             (unsigned long)stats.frames_captured,
             (unsigned long)stats.capture_overruns,
             (unsigned long)stats.frames_played,
             (unsigned long)stats.playback_underruns,
             (unsigned long)stats.playback_level);

      peak_max = 0;
    }
  }
}

/* Public functions ----------------------------------------------------------*/
void TaskAudioTest_Init(void)
{
  BaseType_t result;

  result = xTaskCreate(TaskAudioTest_Entry,
                       "audio_test",
                       TASK_AUDIO_TEST_STACK_WORDS,
                       NULL,
                       TASK_AUDIO_TEST_PRIORITY,
                       NULL);

  configASSERT(result == pdPASS);
}
