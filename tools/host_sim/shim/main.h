/**
  ******************************************************************************
  * @file    main.h  (PC test version)
  * @brief   Stands in for CubeMX's main.h when the firmware is compiled on a
  *          PC. It provides just enough of the STM32 HAL (types, macros and
  *          function names) for the e-load modules to compile unchanged; the
  *          functions themselves are faked in host_hal.c.
  *
  *          Only used by tools/host_sim. The real firmware never sees it.
  ******************************************************************************
  */
#ifndef __MAIN_H
#define __MAIN_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* ---- Basic HAL types -------------------------------------------------------- */
typedef enum { HAL_OK = 0, HAL_ERROR, HAL_BUSY, HAL_TIMEOUT } HAL_StatusTypeDef;
typedef enum { GPIO_PIN_RESET = 0, GPIO_PIN_SET } GPIO_PinState;

typedef struct { int id; } GPIO_TypeDef;
extern GPIO_TypeDef host_gpioa, host_gpiob, host_gpioc;
#define GPIOA (&host_gpioa)
#define GPIOB (&host_gpiob)
#define GPIOC (&host_gpioc)

#define GPIO_PIN_5   ((uint16_t)0x0020)
#define GPIO_PIN_6   ((uint16_t)0x0040)
#define GPIO_PIN_9   ((uint16_t)0x0200)
#define GPIO_PIN_10  ((uint16_t)0x0400)

typedef struct { int dummy; } SPI_HandleTypeDef;
typedef struct { int dummy; } I2C_HandleTypeDef;
typedef struct { int dummy; } IWDG_HandleTypeDef;
typedef struct { int dummy; } DMA_HandleTypeDef;

typedef struct { int id; } ADC_TypeDef;
extern ADC_TypeDef host_adc1;
#define ADC1 (&host_adc1)
typedef struct { ADC_TypeDef *Instance; } ADC_HandleTypeDef;

typedef struct { volatile uint32_t DHR12R1; } DAC_TypeDef;
typedef struct { DAC_TypeDef *Instance; } DAC_HandleTypeDef;

typedef struct { uint32_t arr; uint32_t ccr[4]; } TIM_HandleTypeDef;

typedef struct { volatile uint32_t RDR; } USART_TypeDef;
typedef struct { USART_TypeDef *Instance; } UART_HandleTypeDef;

/* ---- Pins (same names as CubeMX's main.h) ----------------------------------- */
#define LOAD_EN_Pin        GPIO_PIN_9
#define LOAD_EN_GPIO_Port  GPIOA
#define ENC_INT_Pin        GPIO_PIN_10
#define ENC_INT_GPIO_Port  GPIOA
#define PWR_SW_Pin         GPIO_PIN_5
#define PWR_SW_GPIO_Port   GPIOB
#define LCD_CS_Pin         GPIO_PIN_6
#define LCD_CS_GPIO_Port   GPIOB

/* ---- Peripheral constants used by board.c / console.c ----------------------- */
#define ADC_SINGLE_ENDED      0U
#define DMA_IT_HT             0U
#define DAC_CHANNEL_1         0U
#define DAC_ALIGN_12B_R       0U
#define TIM_CHANNEL_2         1U
#define UART_IT_RXNE          1U
#define UART_FLAG_RXNE        1U
#define UART_FLAG_ORE         2U
#define LPUART1_IRQn          91

/* Factory calibration values (typical G474 numbers, read from host memory) */
extern uint16_t host_vrefint_cal;
extern uint16_t host_ts_cal1;
extern uint16_t host_ts_cal2;
#define VREFINT_CAL_ADDR           (&host_vrefint_cal)
#define VREFINT_CAL_VREF           3000U
#define TEMPSENSOR_CAL1_ADDR       (&host_ts_cal1)
#define TEMPSENSOR_CAL2_ADDR       (&host_ts_cal2)
#define TEMPSENSOR_CAL1_TEMP       30
#define TEMPSENSOR_CAL2_TEMP       130
#define TEMPSENSOR_CAL_VREFANALOG  3000U

/* ---- Flash (settings.c) ------------------------------------------------------ */
typedef struct { volatile uint32_t OPTR; } FLASH_TypeDef;
extern FLASH_TypeDef host_flash_regs;
extern uint32_t host_flash_base;
#define FLASH                         (&host_flash_regs)
#define FLASH_BASE                    host_flash_base
#define FLASH_OPTR_DBANK              (1UL << 22)
#define FLASH_TYPEERASE_PAGES         0U
#define FLASH_TYPEPROGRAM_DOUBLEWORD  0U
#define FLASH_BANK_1                  1U
#define FLASH_BANK_2                  2U
#define FLASH_FLAG_ALL_ERRORS         0U
typedef struct
{
  uint32_t TypeErase;
  uint32_t Banks;
  uint32_t Page;
  uint32_t NbPages;
} FLASH_EraseInitTypeDef;

/* ---- Fake HAL functions (host_hal.c) ---------------------------------------- */
extern uint32_t SystemCoreClock;
uint32_t HAL_GetTick(void);
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state);
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin);
HAL_StatusTypeDef HAL_SPI_Transmit(SPI_HandleTypeDef *h, uint8_t *data, uint16_t len, uint32_t timeout);
HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h);
HAL_StatusTypeDef HAL_DAC_Start(DAC_HandleTypeDef *h, uint32_t ch);
HAL_StatusTypeDef HAL_DAC_SetValue(DAC_HandleTypeDef *h, uint32_t ch, uint32_t align, uint32_t value);
HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef *h, uint32_t ch);
HAL_StatusTypeDef HAL_TIM_Base_Start(TIM_HandleTypeDef *h);
HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef *h, uint32_t mode);
HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef *h, uint32_t *buf, uint32_t len);
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc);
HAL_StatusTypeDef HAL_FLASH_Unlock(void);
HAL_StatusTypeDef HAL_FLASH_Lock(void);
HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *e, uint32_t *page_error);
HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t addr, uint64_t data);
void HAL_NVIC_SetPriority(int irq, uint32_t pre, uint32_t sub);
void HAL_NVIC_EnableIRQ(int irq);
void NVIC_SystemReset(void);
void Error_Handler(void);
int host_uart_flag(uint32_t flag);

#define __HAL_TIM_GET_AUTORELOAD(h)          ((h)->arr)
#define __HAL_TIM_SET_COMPARE(h, ch, v)      ((h)->ccr[(ch)] = (v))
#define __HAL_DMA_DISABLE_IT(h, it)          ((void)(h))
#define __HAL_FLASH_CLEAR_FLAG(f)            ((void)0)
#define __HAL_DBGMCU_FREEZE_IWDG()           ((void)0)
#define __HAL_UART_ENABLE_IT(h, it)          ((void)(h))
#define __HAL_UART_GET_FLAG(h, f)            host_uart_flag(f)
#define __HAL_UART_CLEAR_OREFLAG(h)          ((void)(h))

/* Interrupts: the PC test is single-threaded, so these do nothing */
static inline void __disable_irq(void) {}
static inline void __enable_irq(void) {}
static inline uint32_t __get_PRIMASK(void) { return 0U; }
static inline void __set_PRIMASK(uint32_t m) { (void)m; }

#include "stm32g4xx_nucleo.h"

#endif /* __MAIN_H */
