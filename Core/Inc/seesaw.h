/**
  ******************************************************************************
  * @file    seesaw.h
  * @brief   Minimal Adafruit seesaw client over STM32 HAL I2C.
  *
  * seesaw is firmware on a small helper MCU (an ATtiny816 on the ANO board).
  * Every value lives at a (base, register) pair:
  *   write : [base][reg][data...]
  *   read  : [base][reg], wait ~250 us for the helper to fetch it, read data
  * Multi-byte values are big-endian (most significant byte first).
  ******************************************************************************
  */
#ifndef SEESAW_H
#define SEESAW_H

#include "main.h"

/* Module bases */
#define SEESAW_STATUS_BASE        0x00U
#define SEESAW_GPIO_BASE          0x01U
#define SEESAW_ENCODER_BASE       0x11U

/* Status registers */
#define SEESAW_STATUS_HW_ID       0x01U
#define SEESAW_STATUS_VERSION     0x02U
#define SEESAW_STATUS_SWRST       0x7FU

/* GPIO registers (all take/return a 32-bit pin mask) */
#define SEESAW_GPIO_DIRCLR_BULK   0x03U
#define SEESAW_GPIO_BULK          0x04U
#define SEESAW_GPIO_BULK_SET      0x05U
#define SEESAW_GPIO_INTENSET      0x08U
#define SEESAW_GPIO_INTFLAG       0x0AU
#define SEESAW_GPIO_PULLENSET     0x0BU

/* Encoder registers */
#define SEESAW_ENCODER_INTENSET   0x10U
#define SEESAW_ENCODER_POSITION   0x30U
#define SEESAW_ENCODER_DELTA      0x40U

/* Hardware ID codes the seesaw firmware reports */
#define SEESAW_HW_ID_SAMD09       0x55U
#define SEESAW_HW_ID_TINY806      0x84U
#define SEESAW_HW_ID_TINY807      0x85U
#define SEESAW_HW_ID_TINY816      0x86U
#define SEESAW_HW_ID_TINY817      0x87U
#define SEESAW_HW_ID_TINY1616     0x88U
#define SEESAW_HW_ID_TINY1617     0x89U

typedef struct
{
  I2C_HandleTypeDef *hi2c;
  uint8_t addr;       /* 7-bit I2C address, e.g. 0x49 */
  uint8_t hw_id;      /* filled in by Seesaw_Begin */
  uint32_t version;   /* upper 16 bits = Adafruit product number */
} Seesaw;

/* Resets the chip and checks its hardware ID. Returns HAL_OK if found. */
HAL_StatusTypeDef Seesaw_Begin(Seesaw *dev, I2C_HandleTypeDef *hi2c, uint8_t addr);

HAL_StatusTypeDef Seesaw_Write(Seesaw *dev, uint8_t base, uint8_t reg,
                               const uint8_t *data, uint8_t len);
HAL_StatusTypeDef Seesaw_Read(Seesaw *dev, uint8_t base, uint8_t reg,
                              uint8_t *data, uint8_t len);

/* Big-endian 32-bit helpers */
HAL_StatusTypeDef Seesaw_Write32(Seesaw *dev, uint8_t base, uint8_t reg, uint32_t value);
HAL_StatusTypeDef Seesaw_Read32(Seesaw *dev, uint8_t base, uint8_t reg, uint32_t *value);

#endif /* SEESAW_H */
