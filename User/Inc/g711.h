#ifndef G711_H
#define G711_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* G.711 mu-law (PCMU, RTP payload type 0) at 8000 samples per second.
 * One 20 ms RTP packet carries 160 samples, one byte each. */

/* Convert one 16-bit linear sample to one mu-law byte */
uint8_t G711_LinearToUlaw(int16_t sample);

/* Convert one mu-law byte to one 16-bit linear sample */
int16_t G711_UlawToLinear(uint8_t ulaw);

/* Convert a block of samples */
void G711_EncodeUlaw(const int16_t *pcm, uint8_t *out, size_t count);
void G711_DecodeUlaw(const uint8_t *in, int16_t *pcm, size_t count);

#ifdef __cplusplus
}
#endif

#endif /* G711_H */
