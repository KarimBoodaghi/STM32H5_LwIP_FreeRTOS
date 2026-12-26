#ifndef AUDIO_I2S_H
#define AUDIO_I2S_H

#include <stdint.h>
#include <stdbool.h>
#include "FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_SAMPLE_RATE_HZ    (8000U)

/* One audio frame is 20 ms of mono audio: 160 samples of 16 bits.
 * It matches one G.711 RTP packet. */
#define AUDIO_FRAME_SAMPLES     (160U)

/* Tones that the board plays itself instead of the playback buffer */
typedef enum
{
  AUDIO_TONE_NONE = 0,        /* normal operation: play the playback buffer */
  AUDIO_TONE_RING,            /* ring melody of an incoming call */
  AUDIO_TONE_RINGBACK         /* ring-back tone of an outgoing call */
} AudioTone_t;

typedef struct
{
  uint32_t frames_captured;       /* microphone frames delivered by the DMA */
  uint32_t capture_overruns;      /* microphone frames dropped: nobody read them */
  uint32_t frames_played;         /* frames sent to the speaker */
  uint32_t playback_underruns;    /* frames played as silence: buffer was empty */
  uint32_t playback_level;        /* frames waiting in the playback buffer now */
} AudioStats_t;

/* Create the buffers. Returns 0 on success. */
int Audio_Init(void);

/* Start the full-duplex I2S transfer (the clocks MCLK, BCLK and WCLK start)
 * and fill the playback buffer with a little silence. Returns 0 on success. */
int Audio_Start(void);

/* Wait for one microphone frame (160 samples). Returns false on timeout. */
bool Audio_ReadFrame(int16_t *frame, TickType_t timeout);

/* Queue one frame (160 samples) for the speaker. Returns false if the
 * playback buffer is full. It never waits. */
bool Audio_WriteFrame(const int16_t *frame);

/* Play a tone on the speaker (repeated until AUDIO_TONE_NONE is set). The
 * tone is generated in the DMA interrupt, so it needs no frames from a task.
 * While a tone plays, the playback buffer is not used. */
void Audio_PlayTone(AudioTone_t tone);

/* Throw away everything that is waiting in both buffers. The speaker then
 * waits for a few new frames before it plays again. Call it when a call
 * starts, so that no old audio is heard or sent. */
void Audio_Flush(void);

void Audio_GetStats(AudioStats_t *stats);
void Audio_ClearStats(void);

#ifdef __cplusplus
}
#endif

#endif /* AUDIO_I2S_H */
