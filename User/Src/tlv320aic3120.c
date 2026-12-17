/**
  ******************************************************************************
  * @file    tlv320aic3120.c
  * @brief   Driver of the TLV320AIC3120 audio codec (I2C control interface).
  *
  * Clock: the STM32 I2S master delivers MCLK = 2.048 MHz = 256 x 8 kHz, the
  * codec PLL is bypassed and only the dividers are used:
  *   DAC: 2.048 MHz / (NDAC 1 x MDAC 1 x DOSR 256) = 8 kHz
  *   ADC: 2.048 MHz / (NADC 2 x MADC 2 x AOSR 64)  = 8 kHz
  *
  * The register values come from the bare-metal version that was tested on
  * the board. The register numbers were compared with the data sheet.
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "tlv320aic3120.h"
#include "main.h"
#include "i2c.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

/* Private define ------------------------------------------------------------*/
/* 7-bit I2C address of the codec */
#define TLV320_I2C_ADDR         (0x18U)
#define TLV320_I2C_TIMEOUT_MS   (100U)

/* 1: read every register back after writing it and print a warning if the
 * value differs (useful while bringing the board up) */
#define TLV320_VERIFY_WRITES    (1)

/* 1: the automatic gain control of the microphone path is on */
#define TLV320_AGC_ENABLED      (1)

#define TLV320_NO_PAGE          (0xFFU)

/* Private typedef -----------------------------------------------------------*/
typedef struct
{
  uint8_t page;
  uint8_t reg;
  uint8_t value;
} Tlv320Reg_t;

/* Private variables ---------------------------------------------------------*/
/* The page that is selected in the codec now */
static uint8_t s_page = TLV320_NO_PAGE;

static const Tlv320Reg_t s_initSequence[] =
{
  /* Software reset (page 0, register 1) */
  {0, 0x01, 0x01},

  /* Codec clock: PLL bypassed, CODEC_CLKIN = MCLK */
  {0, 0x04, 0x00},

  /* DAC clock dividers: NDAC = 1, MDAC = 1, DOSR = 256 */
  {0, 0x0B, 0x81},
  {0, 0x0C, 0x81},
  {0, 0x0D, 0x01},
  {0, 0x0E, 0x00},

  /* DAC processing block PRB_P5 */
  {0, 0x3C, 0x05},

  /* Audio interface: I2S, 16 bits, BCLK and WCLK are inputs (slave) */
  {0, 0x1B, 0x00},

  /* ADC clock dividers: NADC = 2, MADC = 2, AOSR = 64 */
  {0, 0x12, 0x82},
  {0, 0x13, 0x82},
  {0, 0x14, 0x40},

  /* ADC processing block PRB_R11 */
  {0, 0x3D, 0x0B},

  /* Microphone: MICBIAS 2.5 V, MIC1LP and CM to the MIC PGA with 10 kOhm */
  {1, 0x2E, 0x0A},
  {1, 0x30, 0x40},
  {1, 0x31, 0x40},

  /* ADC channel powered up and not muted */
  {0, 0x51, 0x80},
  {0, 0x52, 0x00},

#if TLV320_AGC_ENABLED
  /* AGC: target -24 dB, hysteresis 2 dB, noise threshold -60 dB,
   * maximum gain 15 dB, attack 4 ms, decay 64 ms, noise debounce 64 ms */
  {0, 0x56, 0xF0},
  {0, 0x57, 0x60},
  {0, 0x58, 0x1E},
  {0, 0x59, 0x00},
  {0, 0x5A, 0x00},
  {0, 0x5B, 0x08},
#endif

  /* Output path: DAC to the mixer, analog volume 0 dB, Class-D speaker driver
   * powered up with 12 dB gain and not muted, headphone driver powered down */
  {1, 0x21, 0x4E},
  {1, 0x23, 0x40},
  {1, 0x28, 0x06},
  {1, 0x2A, 0x0C},
  {1, 0x1F, 0x04},
  {1, 0x20, 0x86},
  {1, 0x24, 0x00},
  {1, 0x26, 0x00},

  /* MIC PGA enabled with 0 dB gain (D7 = 0: the gain bits are used) */
  {1, 0x2F, 0x00},

  /* DAC powered up, left channel data to the DAC, volume 0 dB, not muted */
  {0, 0x3F, 0x94},
  {0, 0x41, 0x00},
  {0, 0x40, 0x04},

  /* GPIO1 shows WCLK (useful to check the frame clock with a scope) */
  {0, 0x33, 0x24},
};

/* Private function prototypes -----------------------------------------------*/
static int Tlv320_SelectPage(uint8_t page);
static int Tlv320_Write(uint8_t page, uint8_t reg, uint8_t value);
static int Tlv320_Read(uint8_t page, uint8_t reg, uint8_t *value);

/* Private functions ---------------------------------------------------------*/
static int Tlv320_SelectPage(uint8_t page)
{
  uint8_t data[2];

  if (page == s_page)
  {
    return 0;
  }

  data[0] = 0x00U;
  data[1] = page;

  if (HAL_I2C_Master_Transmit(&hi2c1, (uint16_t)(TLV320_I2C_ADDR << 1),
                              data, 2U, TLV320_I2C_TIMEOUT_MS) != HAL_OK)
  {
    s_page = TLV320_NO_PAGE;
    return -1;
  }

  s_page = page;

  return 0;
}

static int Tlv320_Write(uint8_t page, uint8_t reg, uint8_t value)
{
  uint8_t data[2];

  if (Tlv320_SelectPage(page) != 0)
  {
    printf("TLV320: cannot select page %u\r\n", (unsigned int)page);
    return -1;
  }

  data[0] = reg;
  data[1] = value;

  if (HAL_I2C_Master_Transmit(&hi2c1, (uint16_t)(TLV320_I2C_ADDR << 1),
                              data, 2U, TLV320_I2C_TIMEOUT_MS) != HAL_OK)
  {
    printf("TLV320: cannot write page %u register 0x%02X\r\n",
           (unsigned int)page, (unsigned int)reg);
    return -1;
  }

#if TLV320_VERIFY_WRITES
  {
    uint8_t read_back = 0U;

    /* Some bits (like the reset bit) clear themselves, so a difference is
     * only a warning */
    if ((Tlv320_Read(page, reg, &read_back) == 0) && (read_back != value))
    {
      printf("TLV320: page %u register 0x%02X: wrote 0x%02X, read 0x%02X\r\n",
             (unsigned int)page, (unsigned int)reg,
             (unsigned int)value, (unsigned int)read_back);
    }
  }
#endif

  return 0;
}

static int Tlv320_Read(uint8_t page, uint8_t reg, uint8_t *value)
{
  if (Tlv320_SelectPage(page) != 0)
  {
    return -1;
  }

  if (HAL_I2C_Master_Transmit(&hi2c1, (uint16_t)(TLV320_I2C_ADDR << 1),
                              &reg, 1U, TLV320_I2C_TIMEOUT_MS) != HAL_OK)
  {
    return -1;
  }

  if (HAL_I2C_Master_Receive(&hi2c1, (uint16_t)(TLV320_I2C_ADDR << 1),
                             value, 1U, TLV320_I2C_TIMEOUT_MS) != HAL_OK)
  {
    return -1;
  }

  return 0;
}

/* Public functions ----------------------------------------------------------*/
int Tlv320_Init(void)
{
  size_t i;

  /* Release the reset pin of the codec */
  HAL_GPIO_WritePin(TLV_RESET_GPIO_Port, TLV_RESET_Pin, GPIO_PIN_SET);
  vTaskDelay(pdMS_TO_TICKS(100));

  s_page = TLV320_NO_PAGE;

  for (i = 0U; i < (sizeof(s_initSequence) / sizeof(s_initSequence[0])); i++)
  {
    if (Tlv320_Write(s_initSequence[i].page, s_initSequence[i].reg,
                     s_initSequence[i].value) != 0)
    {
      return -1;
    }

    if ((s_initSequence[i].page == 0U) && (s_initSequence[i].reg == 0x01U))
    {
      /* After a software reset the codec is on page 0 and needs some time */
      s_page = 0U;
      vTaskDelay(pdMS_TO_TICKS(10));
    }
    else
    {
      vTaskDelay(pdMS_TO_TICKS(1));
    }
  }

  /* Start with a low volume to protect the ears and the speaker */
  Tlv320_SetSpeakerVolume(30U);

  return 0;
}

void Tlv320_SetSpeakerMute(bool mute)
{
  /* Page 0 register 64: D3 = left DAC mute, D2 = right DAC mute.
   * Only the left channel is used. */
  (void)Tlv320_Write(0U, 0x40U, mute ? 0x0CU : 0x04U);
}

void Tlv320_SetSpeakerVolume(uint8_t percent)
{
  int units;

  if (percent == 0U)
  {
    Tlv320_SetSpeakerMute(true);
    return;
  }

  if (percent > 100U)
  {
    percent = 100U;
  }

  /* Page 0 register 65: signed value in steps of 0.5 dB.
   * -40 is -20 dB and +48 is +24 dB. */
  units = -40 + ((88 * (int)percent) / 100);

  (void)Tlv320_Write(0U, 0x41U, (uint8_t)(int8_t)units);
  Tlv320_SetSpeakerMute(false);
}

void Tlv320_SetMicGain(uint8_t gain_db)
{
  if (gain_db > 59U)
  {
    gain_db = 59U;
  }

  /* Page 1 register 47: D7 = 0 selects the gain bits, D6..D0 are in
   * steps of 0.5 dB */
  (void)Tlv320_Write(1U, 0x2FU, (uint8_t)(gain_db * 2U));
}
