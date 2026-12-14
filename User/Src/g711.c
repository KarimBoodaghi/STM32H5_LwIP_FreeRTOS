/**
  ******************************************************************************
  * @file    g711.c
  * @brief   G.711 mu-law (PCMU) encoder and decoder.
  *          The codec is kept in its own file so that another codec (for
  *          example Opus) can be added next to it later.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "g711.h"

/* Private define ------------------------------------------------------------*/
#define ULAW_BIAS   (0x84)
#define ULAW_CLIP   (32635)

/* Public functions ----------------------------------------------------------*/
uint8_t G711_LinearToUlaw(int16_t sample)
{
  int magnitude = sample;
  int sign = 0;
  int exponent = 7;
  int mantissa;
  int mask;

  if (magnitude < 0)
  {
    magnitude = -magnitude;
    sign = 0x80;
  }

  if (magnitude > ULAW_CLIP)
  {
    magnitude = ULAW_CLIP;
  }

  magnitude += ULAW_BIAS;

  /* The exponent is the position of the highest set bit between bit 14 and bit 7 */
  for (mask = 0x4000; ((magnitude & mask) == 0) && (exponent > 0); mask >>= 1)
  {
    exponent--;
  }

  mantissa = (magnitude >> (exponent + 3)) & 0x0F;

  return (uint8_t)(~(sign | (exponent << 4) | mantissa));
}

int16_t G711_UlawToLinear(uint8_t ulaw)
{
  int value = (int)((uint8_t)~ulaw);
  int sign = value & 0x80;
  int exponent = (value >> 4) & 0x07;
  int mantissa = value & 0x0F;
  int sample;

  sample = (((mantissa << 3) + ULAW_BIAS) << exponent) - ULAW_BIAS;

  return (int16_t)(sign ? -sample : sample);
}

void G711_EncodeUlaw(const int16_t *pcm, uint8_t *out, size_t count)
{
  size_t i;

  for (i = 0U; i < count; i++)
  {
    out[i] = G711_LinearToUlaw(pcm[i]);
  }
}

void G711_DecodeUlaw(const uint8_t *in, int16_t *pcm, size_t count)
{
  size_t i;

  for (i = 0U; i < count; i++)
  {
    pcm[i] = G711_UlawToLinear(in[i]);
  }
}
