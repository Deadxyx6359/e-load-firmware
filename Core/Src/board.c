/**
  ******************************************************************************
  * @file    board.c
  * @brief   Hardware layer: ADC + DMA input, DAC / LOAD_EN / fan output.
  ******************************************************************************
  */
#include "board.h"
#include "control.h"
#include "sim_load.h"

/* Handles created by CubeMX in main.c */
extern ADC_HandleTypeDef hadc1;
extern DMA_HandleTypeDef hdma_adc1;
extern DAC_HandleTypeDef hdac1;
extern TIM_HandleTypeDef htim3;
extern TIM_HandleTypeDef htim6;

/* ADC1 rank order, as set in CubeMX (Rank 1 = index 0) */
enum
{
  RANK_VMON = 0,   /* PA0, ADC1_IN1  */
  RANK_IMON1,      /* PA1, ADC1_IN2  */
  RANK_IMON2,      /* PB0, ADC1_IN15 */
  RANK_IMON3,      /* PC1, ADC1_IN7  */
  RANK_NTC1,       /* PC0, ADC1_IN6  (J1-10, heatsink 1) */
  RANK_VREFINT,
  RANK_TEMP,
  RANK_NTC2,       /* PC2, ADC1_IN8  (J1-11, heatsink 2) */
  RANK_NTC3,       /* PC3, ADC1_IN9  (J1-12, heatsink 3) */
  RANK_COUNT
};

/* 16x hardware oversampling with no shift: each result is the SUM of 16
   12-bit readings, so full scale is 16 x 4095 */
#define OVERSAMPLE_N        16.0f
#define ADC_FULL_SCALE      (OVERSAMPLE_N * 4095.0f)

static volatile uint16_t adc_buf[RANK_COUNT];
static volatile uint32_t sample_count;
static float dac_volts;
static bool load_enabled;
static float fan_percent;
static float vdda = 3.3f;

void Board_Init(void)
{
  Board_KillOutput();

  if (HAL_DAC_Start(&hdac1, DAC_CHANNEL_1) != HAL_OK)
  {
    Error_Handler();
  }
  Board_SetDacVolts(0.0f);

  if (HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_2) != HAL_OK)
  {
    Error_Handler();
  }
  Board_SetFanPercent(100.0f);   /* full until the first temperature reading */

  /* Offset calibration must run while the ADC is disabled */
  if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_SINGLE_ENDED) != HAL_OK)
  {
    Error_Handler();
  }
  if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adc_buf, RANK_COUNT) != HAL_OK)
  {
    Error_Handler();
  }
  /* Only the "whole sequence done" interrupt is wanted, not "half done" */
  __HAL_DMA_DISABLE_IT(&hdma_adc1, DMA_IT_HT);

  /* TIM6 update event = ADC trigger, 1000 times a second */
  if (HAL_TIM_Base_Start(&htim6) != HAL_OK)
  {
    Error_Handler();
  }
}

/* DMA has copied all 7 results: this is the 1 kHz control tick */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    sample_count++;
    Control_Tick();
  }
}

static float pin_volts(uint32_t rank)
{
  return ((float)adc_buf[rank] / ADC_FULL_SCALE) * vdda;
}

void Board_ReadAnalog(BoardAnalog *a)
{
  float vref_raw = (float)adc_buf[RANK_VREFINT] / OVERSAMPLE_N;
  float ts_raw;
  float cal1 = (float)*TEMPSENSOR_CAL1_ADDR;
  float cal2 = (float)*TEMPSENSOR_CAL2_ADDR;

  /* VREFINT was measured at the factory with VDDA = 3.0 V, which lets the
     real VDDA be worked out instead of assuming 3.3 V */
  if (vref_raw > 100.0f)
  {
    vdda = ((float)VREFINT_CAL_VREF / 1000.0f) * (float)*VREFINT_CAL_ADDR / vref_raw;
  }
  a->vdda = vdda;

  a->vmon    = pin_volts(RANK_VMON);
  a->imon[0] = pin_volts(RANK_IMON1);
  a->imon[1] = pin_volts(RANK_IMON2);
  a->imon[2] = pin_volts(RANK_IMON3);
  a->ntc[0]  = pin_volts(RANK_NTC1);
  a->ntc[1]  = pin_volts(RANK_NTC2);
  a->ntc[2]  = pin_volts(RANK_NTC3);

  /* Internal sensor: factory points at 30 C and 130 C, also taken at 3.0 V */
  ts_raw = ((float)adc_buf[RANK_TEMP] / OVERSAMPLE_N) * vdda /
           ((float)TEMPSENSOR_CAL_VREFANALOG / 1000.0f);
  a->t_mcu = ((float)(TEMPSENSOR_CAL2_TEMP - TEMPSENSOR_CAL1_TEMP) / (cal2 - cal1)) *
             (ts_raw - cal1) + (float)TEMPSENSOR_CAL1_TEMP;

#if ELOAD_SIMULATION
  Sim_OverrideAnalog(a);
#endif
}

void Board_SetDacVolts(float volts)
{
  uint32_t code;

  if (volts < 0.0f)
  {
    volts = 0.0f;
  }
  if (volts > vdda)
  {
    volts = vdda;
  }
  dac_volts = volts;
  code = (uint32_t)((volts / vdda) * 4095.0f + 0.5f);
  if (code > 4095U)
  {
    code = 4095U;
  }
  (void)HAL_DAC_SetValue(&hdac1, DAC_CHANNEL_1, DAC_ALIGN_12B_R, code);
}

float Board_GetDacVolts(void)
{
  return dac_volts;
}

void Board_SetLoadEnable(bool on)
{
  load_enabled = on;
  HAL_GPIO_WritePin(LOAD_EN_GPIO_Port, LOAD_EN_Pin, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

bool Board_GetLoadEnable(void)
{
  return load_enabled;
}

void Board_KillOutput(void)
{
  /* Enable first: the hardware clamp acts even if the DAC write were lost */
  load_enabled = false;
  HAL_GPIO_WritePin(LOAD_EN_GPIO_Port, LOAD_EN_Pin, GPIO_PIN_RESET);
  dac_volts = 0.0f;
  if (hdac1.Instance != NULL)   /* NULL if called before the DAC was set up */
  {
    hdac1.Instance->DHR12R1 = 0U;
  }
}

void Board_SetFanPercent(float percent)
{
  uint32_t period = __HAL_TIM_GET_AUTORELOAD(&htim3) + 1U;

  if (percent < 0.0f)
  {
    percent = 0.0f;
  }
  if (percent > 100.0f)
  {
    percent = 100.0f;
  }
  fan_percent = percent;
  __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_2, (uint32_t)((percent / 100.0f) * (float)period));
}

float Board_GetFanPercent(void)
{
  return fan_percent;
}

bool Board_PowerSwitchOn(void)
{
#if ELOAD_TOGGLE_FITTED
  /* Toggle connects PWR_SW to GND when ON; the internal pull-up reads OFF if
     the wire is broken, which is the safe direction */
  return HAL_GPIO_ReadPin(PWR_SW_GPIO_Port, PWR_SW_Pin) == GPIO_PIN_RESET;
#else
  return true;
#endif
}

uint32_t Board_SampleCount(void)
{
  return sample_count;
}
