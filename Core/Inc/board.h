/**
  ******************************************************************************
  * @file    board.h
  * @brief   Hardware layer: the only code that touches the e-load's pins.
  *
  *   Outputs: DAC setpoint (SET_NUC, A2), LOAD_EN (D8), fan PWM (D9)
  *   Inputs:  VMON (A0), IMON1-3 (A1, A3, A4), NTC (A5), PWR_SW toggle (D4)
  *            plus the chip's internal reference (VREFINT) and temperature
  *
  * TIM6 triggers ADC1 1000 times a second. DMA (Direct Memory Access) copies
  * the 7 results into a buffer, and its "complete" interrupt runs
  * Control_Tick(), so the control loop always works on fresh readings and is
  * never held up by the display or the serial port.
  *
  * With ELOAD_SIMULATION = 1 the three analog pins are replaced by the
  * simulated load (sim_load.c); everything above this layer is unchanged.
  ******************************************************************************
  */
#ifndef BOARD_H
#define BOARD_H

#include "main.h"
#include <stdbool.h>
#include "eload_config.h"

/* Pin voltages after one ADC sequence (volts at the STM32 pin) */
typedef struct
{
  float vmon;            /* DUT voltage divider output */
  float imon[N_CH];      /* current-monitor amplifier outputs */
  float ntc[N_CH];       /* heatsink thermistor dividers NTC1-3 (one per channel heatsink) */
  float vdda;            /* measured analog supply (normally ~3.3 V) */
  float t_mcu;           /* STM32 internal temperature, degrees C */
} BoardAnalog;

/* Starts the DAC, fan PWM, ADC + DMA and the 1 kHz trigger. Output is off. */
void Board_Init(void);

/* Latest pin voltages (call from the control interrupt) */
void Board_ReadAnalog(BoardAnalog *a);

/* Setpoint DAC, in volts at the SET_NUC pin (clamped to 0..VDDA) */
void  Board_SetDacVolts(float volts);
float Board_GetDacVolts(void);

/* LOAD_EN: high lets the setpoint through; low shorts SET_IN to ground */
void Board_SetLoadEnable(bool on);
bool Board_GetLoadEnable(void);

/* Immediately: LOAD_EN low and DAC to 0 V. Safe from any context. */
void Board_KillOutput(void);

/* Fan PWM duty, 0-100 % */
void  Board_SetFanPercent(float percent);
float Board_GetFanPercent(void);

/* True when the front-panel toggle is ON (always true if not fitted) */
bool Board_PowerSwitchOn(void);

/* Counts completed ADC sequences; the watchdog uses it to check that the
   control interrupt is still running */
uint32_t Board_SampleCount(void);

#endif /* BOARD_H */
