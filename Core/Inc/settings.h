/**
  ******************************************************************************
  * @file    settings.h
  * @brief   User settings and calibration, kept in the last page of flash so
  *          they survive power-off (BOOT loads them, SHUTDOWN saves them).
  ******************************************************************************
  */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdbool.h>
#include <stdint.h>
#include "eload_config.h"

typedef enum
{
  LOG_OFF = 0,
  LOG_1HZ,
  LOG_10HZ,
  LOG_RATE_COUNT
} LogRate;

typedef enum
{
  FAN_AUTO = 0,
  FAN_MAX,
  FAN_MODE_COUNT
} FanMode;

typedef struct
{
  /* Calibration against a multimeter (gain 1.0 / offset 0 = uncalibrated) */
  float v_gain;
  float v_offset;
  float i_gain[N_CH];

  /* Last value used in each manual mode */
  float cc_amps;
  float cp_watts;
  float cr_ohms;

  /* I-V sweep */
  float sweep_start_a;
  float sweep_stop_a;
  uint16_t sweep_points;
  uint16_t sweep_dwell_ms;

  /* Load profile */
  uint8_t profile_id;
  uint8_t reserved0;
  uint16_t profile_repeats;
  float profile_peak_a;

  /* Thermal test */
  float therm_start_w;
  float therm_step_w;
  float therm_max_w;
  uint16_t therm_min_hold_s;
  uint16_t reserved1;

  /* General */
  float uv_cutoff_v;     /* 0 = off; stop the load when the DUT drops below this */
  float p_limit_w;       /* total power limit, <= P_MAX */
  uint8_t log_rate;      /* LogRate */
  uint8_t fan_mode;      /* FanMode */
  uint8_t trim_on;       /* closed-loop current trim */
  uint8_t reserved2;
} Settings;

/* The live settings everyone reads and the menus edit */
Settings *Settings_Get(void);

void Settings_SetDefaults(Settings *s);

/* Loads the saved copy; returns false (and uses defaults) if none is valid */
bool Settings_Load(void);

/* Writes to flash if anything changed. Only call with the output off: on a
   single-bank chip the CPU stalls for ~20 ms while the page erases. */
bool Settings_Save(void);

#endif /* SETTINGS_H */
