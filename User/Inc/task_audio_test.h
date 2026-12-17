#ifndef TASK_AUDIO_TEST_H
#define TASK_AUDIO_TEST_H

#ifdef __cplusplus
extern "C" {
#endif

/* Create the audio test thread (native FreeRTOS API).
 * It starts the I2S audio and the TLV320AIC3120 and then either plays a
 * 1 kHz tone or sends the microphone to the speaker (see the define at the
 * top of task_audio_test.c). Once per second it prints statistics. */
void TaskAudioTest_Init(void);

#ifdef __cplusplus
}
#endif

#endif /* TASK_AUDIO_TEST_H */
