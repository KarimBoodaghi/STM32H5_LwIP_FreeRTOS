/**
  ******************************************************************************
  * @file    audio_i2s.c
  * @brief   Full-duplex audio on I2S3 with GPDMA (microphone and speaker of
  *          the TLV320AIC3120), 8000 samples per second, 16 bits.
  *
  * How it works
  *   One circular DMA buffer per direction, each with two halves of 20 ms.
  *   The DMA fills the receive halves and empties the transmit halves all the
  *   time. When a half is finished, the DMA interrupt calls
  *   Audio_ProcessHalf(), which
  *     - takes the 160 microphone samples of the received half and puts them
  *       into the capture stream buffer, and
  *     - fills the transmit half that has just been played with the next
  *       160 speaker samples from the playback stream buffer (or silence).
  *   A task reads the capture stream buffer and writes the playback stream
  *   buffer, one frame of 20 ms at a time. Each stream buffer has exactly one
  *   writer and one reader, so it is safe between the interrupt and the task.
  *
  * Only the left channel is used; the speaker sample is copied to both
  * channels of the I2S frame.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "audio_i2s.h"
#include "main.h"
#include "i2s.h"
#include "task.h"
#include "stream_buffer.h"
#include <string.h>

/* Private define ------------------------------------------------------------*/
#define FRAME_BYTES             (AUDIO_FRAME_SAMPLES * sizeof(int16_t))

/* One half of a DMA buffer: 160 stereo sample pairs = 320 half-words */
#define HALF_WORDS              (AUDIO_FRAME_SAMPLES * 2U)
#define DMA_WORDS               (HALF_WORDS * 2U)

#define CAPTURE_FRAMES          (8U)
#define PLAYBACK_FRAMES         (10U)

/* The speaker starts when this many frames are waiting. It absorbs the
 * variation of the arrival time of the network packets (3 x 20 ms = 60 ms). */
#define PREBUFFER_FRAMES        (3U)

/* Private variables ---------------------------------------------------------*/
static int16_t s_txDma[DMA_WORDS] __ALIGNED(4);
static int16_t s_rxDma[DMA_WORDS] __ALIGNED(4);

static StreamBufferHandle_t s_capture = NULL;    /* interrupt -> task */
static StreamBufferHandle_t s_playback = NULL;   /* task -> interrupt */

static int16_t s_isrMono[AUDIO_FRAME_SAMPLES];   /* work area of the interrupt */
static bool s_playbackPrimed = false;

static volatile uint32_t s_framesCaptured = 0U;
static volatile uint32_t s_captureOverruns = 0U;
static volatile uint32_t s_framesPlayed = 0U;
static volatile uint32_t s_playbackUnderruns = 0U;

/* Private function prototypes -----------------------------------------------*/
static void Audio_ProcessHalf(uint32_t half);

/* Private functions ---------------------------------------------------------*/

/* Runs in the DMA interrupt: once for each finished half, so every 20 ms */
static void Audio_ProcessHalf(uint32_t half)
{
  const int16_t *rx = &s_rxDma[half * HALF_WORDS];
  int16_t *tx = &s_txDma[half * HALF_WORDS];
  BaseType_t woken = pdFALSE;
  uint32_t i;

  /* Microphone: copy the left channel of the received half */
  for (i = 0U; i < AUDIO_FRAME_SAMPLES; i++)
  {
    s_isrMono[i] = rx[2U * i];
  }

  if (xStreamBufferSpacesAvailable(s_capture) >= FRAME_BYTES)
  {
    (void)xStreamBufferSendFromISR(s_capture, s_isrMono, FRAME_BYTES, &woken);
  }
  else
  {
    s_captureOverruns++;
  }

  s_framesCaptured++;

  /* Speaker: wait until enough frames are buffered, then play continuously */
  if (!s_playbackPrimed &&
      (xStreamBufferBytesAvailable(s_playback) >= (PREBUFFER_FRAMES * FRAME_BYTES)))
  {
    s_playbackPrimed = true;
  }

  if (s_playbackPrimed &&
      (xStreamBufferBytesAvailable(s_playback) >= FRAME_BYTES))
  {
    (void)xStreamBufferReceiveFromISR(s_playback, s_isrMono, FRAME_BYTES, &woken);

    for (i = 0U; i < AUDIO_FRAME_SAMPLES; i++)
    {
      tx[2U * i] = s_isrMono[i];
      tx[(2U * i) + 1U] = s_isrMono[i];
    }
  }
  else
  {
    memset(tx, 0, HALF_WORDS * sizeof(int16_t));

    if (s_playbackPrimed)
    {
      /* The buffer ran empty: wait for the buffer to fill up again */
      s_playbackPrimed = false;
      s_playbackUnderruns++;
    }
  }

  s_framesPlayed++;

  portYIELD_FROM_ISR(woken);
}

/* The receive DMA channel calls these at the middle and at the end of its
 * buffer (the HAL uses the receive channel for both directions). */
void HAL_I2SEx_TxRxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
  if (hi2s == &hi2s3)
  {
    Audio_ProcessHalf(0U);
  }
}

void HAL_I2SEx_TxRxCpltCallback(I2S_HandleTypeDef *hi2s)
{
  if (hi2s == &hi2s3)
  {
    Audio_ProcessHalf(1U);
  }
}

/* Public functions ----------------------------------------------------------*/
int Audio_Init(void)
{
  s_capture = xStreamBufferCreate(CAPTURE_FRAMES * FRAME_BYTES, FRAME_BYTES);
  s_playback = xStreamBufferCreate(PLAYBACK_FRAMES * FRAME_BYTES, FRAME_BYTES);

  if ((s_capture == NULL) || (s_playback == NULL))
  {
    return -1;
  }

  return 0;
}

int Audio_Start(void)
{
  static const int16_t silence[AUDIO_FRAME_SAMPLES] = {0};
  uint32_t i;

  if ((s_capture == NULL) || (s_playback == NULL))
  {
    return -1;
  }

  memset(s_txDma, 0, sizeof(s_txDma));
  memset(s_rxDma, 0, sizeof(s_rxDma));
  Audio_ClearStats();

  /* Start with a few frames of silence, so that the buffer has some margin */
  for (i = 0U; i < PREBUFFER_FRAMES; i++)
  {
    (void)xStreamBufferSend(s_playback, silence, FRAME_BYTES, 0U);
  }

  s_playbackPrimed = true;

  /* One call starts both the transmit and the receive DMA. The size is in
   * 16-bit words for the whole buffer (both halves). */
  if (HAL_I2SEx_TransmitReceive_DMA(&hi2s3, (const uint16_t *)s_txDma,
                                    (uint16_t *)s_rxDma, DMA_WORDS) != HAL_OK)
  {
    return -1;
  }

  return 0;
}

bool Audio_ReadFrame(int16_t *frame, TickType_t timeout)
{
  size_t got;

  got = xStreamBufferReceive(s_capture, frame, FRAME_BYTES, timeout);

  return (got == FRAME_BYTES);
}

bool Audio_WriteFrame(const int16_t *frame)
{
  if (xStreamBufferSpacesAvailable(s_playback) < FRAME_BYTES)
  {
    return false;
  }

  return (xStreamBufferSend(s_playback, frame, FRAME_BYTES, 0U) == FRAME_BYTES);
}

void Audio_Flush(void)
{
  /* xStreamBufferReset() works inside a critical section, so it is safe
   * while the DMA interrupt uses the buffers. It does nothing if a task
   * is blocked on the buffer; nobody is when this is called. */
  (void)xStreamBufferReset(s_capture);
  (void)xStreamBufferReset(s_playback);
  s_playbackPrimed = false;
}

void Audio_GetStats(AudioStats_t *stats)
{
  stats->frames_captured = s_framesCaptured;
  stats->capture_overruns = s_captureOverruns;
  stats->frames_played = s_framesPlayed;
  stats->playback_underruns = s_playbackUnderruns;
  stats->playback_level = (uint32_t)(xStreamBufferBytesAvailable(s_playback) / FRAME_BYTES);
}

void Audio_ClearStats(void)
{
  s_framesCaptured = 0U;
  s_captureOverruns = 0U;
  s_framesPlayed = 0U;
  s_playbackUnderruns = 0U;
}
