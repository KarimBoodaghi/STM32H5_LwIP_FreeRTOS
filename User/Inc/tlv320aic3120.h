#ifndef TLV320AIC3120_H
#define TLV320AIC3120_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Initialize the TLV320AIC3120 for 8000 samples per second, 16-bit I2S, codec
 * in slave mode. The I2S master (MCLK, BCLK, WCLK) should already be running.
 * Call it from a task, because it waits with vTaskDelay().
 * Returns 0 on success, -1 on an I2C error. */
int Tlv320_Init(void);

/* Speaker volume in percent: 0 mutes the DAC, 1..100 maps to -20 dB..+24 dB */
void Tlv320_SetSpeakerVolume(uint8_t percent);

/* Mute or unmute the DAC */
void Tlv320_SetSpeakerMute(bool mute);

/* Microphone amplifier gain in dB, 0..59 (steps of 0.5 dB are not used) */
void Tlv320_SetMicGain(uint8_t gain_db);

#ifdef __cplusplus
}
#endif

#endif /* TLV320AIC3120_H */
