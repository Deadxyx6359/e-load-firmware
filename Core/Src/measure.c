/**
  ******************************************************************************
  * @file    measure.c
  * @brief   Pin voltages -> engineering units (see measure.h).
  ******************************************************************************
  */
#include "measure.h"
#include "settings.h"
#include <math.h>

/* Volts at the IMON pin per amp in one channel: shunt x amplifier gain */
#define IMON_V_PER_A   (SHUNT_OHMS * IMON_GAIN)

static float imon_zero[N_CH];

void Measure_SetZero(const float zero_volts[N_CH])
{
  for (uint32_t k = 0; k < N_CH; k++)
  {
    imon_zero[k] = zero_volts[k];
  }
}

float Measure_GetZero(uint32_t ch)
{
  return (ch < N_CH) ? imon_zero[ch] : 0.0f;
}

bool Measure_NtcToCelsius(float v_pin, float vdda, float *t_c)
{
  float r;

  /* Near either rail means a broken wire or a short, not a temperature */
  if ((v_pin < (0.02f * vdda)) || (v_pin > (0.98f * vdda)))
  {
    return false;
  }
  /* Fixed resistor on top (from 3V3), NTC on the bottom */
  r = NTC_R_FIXED * v_pin / (vdda - v_pin);
  /* Beta equation: 1/T = 1/T25 + ln(R/R25) / beta, temperatures in kelvin */
  *t_c = (1.0f / ((1.0f / 298.15f) + (logf(r / NTC_R25) / NTC_BETA))) - 273.15f;
  return true;
}

void Measure_Convert(const BoardAnalog *a, Meas *m)
{
  const Settings *s = Settings_Get();

  m->v = ((a->vmon / VMON_RATIO) * s->v_gain) + s->v_offset;
  if (m->v < 0.0f)
  {
    m->v = 0.0f;
  }

  m->i = 0.0f;
  for (uint32_t k = 0; k < N_CH; k++)
  {
    m->i_ch[k] = ((a->imon[k] - imon_zero[k]) / IMON_V_PER_A) * s->i_gain[k];
    m->i += m->i_ch[k];
  }
  m->p = m->v * m->i;

  /* Heatsinks: convert each fitted NTC; the hottest one is the one that
     matters for protection. Unfitted sensors copy heatsink 1. */
  m->ntc_ok = true;
  m->ntc_bad = 0;
  m->hottest = 1;
  m->t_sink = -273.0f;
  for (uint32_t k = 0; k < N_CH; k++)
  {
    if (k >= N_NTC)
    {
      m->t_sinks[k] = m->t_sinks[0];
      continue;
    }
    if (!Measure_NtcToCelsius(a->ntc[k], a->vdda, &m->t_sinks[k]))
    {
      m->t_sinks[k] = 0.0f;
      if (m->ntc_ok)
      {
        m->ntc_bad = (uint8_t)(k + 1U);
      }
      m->ntc_ok = false;
    }
    else if (m->t_sinks[k] > m->t_sink)
    {
      m->t_sink = m->t_sinks[k];
      m->hottest = (uint8_t)(k + 1U);
    }
  }
  if (!m->ntc_ok || (m->t_sink < -100.0f))
  {
    m->t_sink = 0.0f;
  }
  m->t_mcu = a->t_mcu;
  m->vdda = a->vdda;
}
