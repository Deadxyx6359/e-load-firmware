/**
  ******************************************************************************
  * @file    measure.h
  * @brief   Turns pin voltages into volts, amps, watts and degrees, using the
  *          schematic's scaling, the zero offsets found in CALIBRATE and the
  *          multimeter gain calibration from the settings.
  ******************************************************************************
  */
#ifndef MEASURE_H
#define MEASURE_H

#include <stdbool.h>
#include "board.h"

typedef struct
{
  float v;              /* DUT voltage, V */
  float i_ch[N_CH];     /* current in each channel, A */
  float i;              /* total current, A */
  float p;              /* power taken from the DUT, W */
  float t_sink;         /* hottest fitted heatsink, C (what protection, fan and limits use) */
  float t_sinks[N_CH];  /* each heatsink, C; copies of heatsink 1 when N_NTC is 1 */
  bool  ntc_ok;         /* false if any fitted NTC reads open or shorted */
  uint8_t ntc_bad;      /* 1-3 = first thermistor reading open/shorted, 0 = all fine */
  uint8_t hottest;      /* 1-3 = which heatsink is hottest */
  float t_mcu;          /* STM32 die temperature, C */
  float vdda;           /* analog supply, V */
} Meas;

void Measure_Convert(const BoardAnalog *a, Meas *m);

/* Current-monitor outputs (volts) measured with the load off */
void Measure_SetZero(const float zero_volts[N_CH]);
float Measure_GetZero(uint32_t ch);

/* NTC divider voltage -> temperature; returns false if open or shorted */
bool Measure_NtcToCelsius(float v_pin, float vdda, float *t_c);

#endif /* MEASURE_H */
