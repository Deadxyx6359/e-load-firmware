/**
  ******************************************************************************
  * @file    seesaw.c
  * @brief   Minimal Adafruit seesaw client over STM32 HAL I2C.
  ******************************************************************************
  */
#include "seesaw.h"
#include <string.h>

#define I2C_TIMEOUT_MS      10U
#define READ_DELAY_US       250U   /* time the helper MCU needs to fetch a value */
#define RESET_WAIT_MS       100U   /* helper MCU reboot time after a software reset */
#define MAX_WRITE_LEN       8U

/* Microsecond delay using the Cortex-M4 cycle counter (DWT = Data Watchpoint
   and Trace unit, whose CYCCNT register counts CPU clock cycles) */
static void delay_us(uint32_t us)
{
  uint32_t start;
  uint32_t cycles = (SystemCoreClock / 1000000U) * us;

  if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0U)
  {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  }

  start = DWT->CYCCNT;
  while ((DWT->CYCCNT - start) < cycles)
  {
  }
}

/* HAL wants the 7-bit address shifted left by one (bit 0 is the R/W bit) */
static uint16_t hal_addr(const Seesaw *dev)
{
  return (uint16_t)((uint16_t)dev->addr << 1);
}

HAL_StatusTypeDef Seesaw_Write(Seesaw *dev, uint8_t base, uint8_t reg,
                               const uint8_t *data, uint8_t len)
{
  uint8_t buf[2U + MAX_WRITE_LEN];

  if (len > MAX_WRITE_LEN)
  {
    return HAL_ERROR;
  }

  buf[0] = base;
  buf[1] = reg;
  if (len > 0U)
  {
    memcpy(&buf[2], data, len);
  }
  return HAL_I2C_Master_Transmit(dev->hi2c, hal_addr(dev), buf, (uint16_t)(2U + len),
                                 I2C_TIMEOUT_MS);
}

HAL_StatusTypeDef Seesaw_Read(Seesaw *dev, uint8_t base, uint8_t reg,
                              uint8_t *data, uint8_t len)
{
  uint8_t prefix[2] = { base, reg };
  HAL_StatusTypeDef status;

  status = HAL_I2C_Master_Transmit(dev->hi2c, hal_addr(dev), prefix, 2, I2C_TIMEOUT_MS);
  if (status != HAL_OK)
  {
    return status;
  }
  delay_us(READ_DELAY_US);
  return HAL_I2C_Master_Receive(dev->hi2c, hal_addr(dev), data, len, I2C_TIMEOUT_MS);
}

HAL_StatusTypeDef Seesaw_Write32(Seesaw *dev, uint8_t base, uint8_t reg, uint32_t value)
{
  uint8_t buf[4] = { (uint8_t)(value >> 24), (uint8_t)(value >> 16),
                     (uint8_t)(value >> 8), (uint8_t)value };

  return Seesaw_Write(dev, base, reg, buf, 4);
}

HAL_StatusTypeDef Seesaw_Read32(Seesaw *dev, uint8_t base, uint8_t reg, uint32_t *value)
{
  uint8_t buf[4];
  HAL_StatusTypeDef status = Seesaw_Read(dev, base, reg, buf, 4);

  if (status == HAL_OK)
  {
    *value = ((uint32_t)buf[0] << 24) | ((uint32_t)buf[1] << 16) |
             ((uint32_t)buf[2] << 8) | (uint32_t)buf[3];
  }
  return status;
}

static int is_known_hw_id(uint8_t id)
{
  return (id == SEESAW_HW_ID_SAMD09) || (id == SEESAW_HW_ID_TINY806) ||
         (id == SEESAW_HW_ID_TINY807) || (id == SEESAW_HW_ID_TINY816) ||
         (id == SEESAW_HW_ID_TINY817) || (id == SEESAW_HW_ID_TINY1616) ||
         (id == SEESAW_HW_ID_TINY1617);
}

HAL_StatusTypeDef Seesaw_Begin(Seesaw *dev, I2C_HandleTypeDef *hi2c, uint8_t addr)
{
  uint8_t reset_cmd = 0xFF;

  dev->hi2c = hi2c;
  dev->addr = addr;
  dev->hw_id = 0;
  dev->version = 0;

  /* Is anything answering at this address? (sends just the address byte) */
  if (HAL_I2C_IsDeviceReady(hi2c, hal_addr(dev), 3, I2C_TIMEOUT_MS) != HAL_OK)
  {
    return HAL_ERROR;
  }

  if (Seesaw_Write(dev, SEESAW_STATUS_BASE, SEESAW_STATUS_SWRST, &reset_cmd, 1) != HAL_OK)
  {
    return HAL_ERROR;
  }
  HAL_Delay(RESET_WAIT_MS);

  for (uint32_t attempt = 0; attempt < 10U; attempt++)
  {
    if ((Seesaw_Read(dev, SEESAW_STATUS_BASE, SEESAW_STATUS_HW_ID, &dev->hw_id, 1) == HAL_OK) &&
        is_known_hw_id(dev->hw_id))
    {
      return Seesaw_Read32(dev, SEESAW_STATUS_BASE, SEESAW_STATUS_VERSION, &dev->version);
    }
    HAL_Delay(10);
  }
  return HAL_ERROR;
}
