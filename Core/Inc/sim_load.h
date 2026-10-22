/**
  ******************************************************************************
  * @file    sim_load.h
  * @brief   Software model of the e-load hardware, used until the PCB exists.
  *
  * It reads the real DAC and LOAD_EN outputs, works out what the three
  * channels, the DUT (Device Under Test) and the heatsinks would do, and
  * produces the voltages the VMON / IMON / NTC pins would see. The
  * measurement, control and protection code then runs exactly as it will on
  * real hardware.
  *
  * Modelled: DUT = voltage source + internal resistance + current limit
  * (+ optional battery capacity), small channel gain/offset mismatches,
  * the 100 uF input capacitor and 100k divider (so disconnecting is not
  * instant), MOSFET dissipation heating three heatsinks, the fan, noise.
  * Faults can be injected from the serial console to test protection.
  ******************************************************************************
  */
#ifndef SIM_LOAD_H
#define SIM_LOAD_H

#include <stdbool.h>
#include <stdint.h>
#include "board.h"

typedef enum
{
  SIM_NTC_OK = 0,
  SIM_NTC_OPEN,
  SIM_NTC_SHORT
} SimNtc;

typedef struct
{
  bool   dut_connected;
  float  voc;             /* DUT open-circuit voltage, V */
  float  rint;            /* DUT internal resistance, ohms */
  float  ilimit;          /* DUT current limit, A (bench supply CC limit) */
  float  capacity_ah;     /* 0 = ideal source; >0 = battery that sags as it empties */
  float  t_ambient;       /* C */
  float  thermal_speedup; /* 1 = real time; larger = heatsinks warm faster */
  uint8_t short_ch;       /* 1-3 = that MOSFET is shorted (ignores the setpoint); 0 = none */
  uint8_t open_ch;        /* 1-3 = that channel is open (blown fuse / dead part); 0 = none */
  SimNtc ntc;
  uint8_t ntc_ch;         /* which thermistor (1-3) the ntc fault applies to */
} SimParams;

/* The live parameters; the console and settings screen change these */
SimParams *Sim_Params(void);

/* Advance the model by dt seconds (called from the control interrupt) */
void Sim_Step(float dt);

/* Replace the measured analog pin voltages with the model's */
void Sim_OverrideAnalog(BoardAnalog *a);

/* For the console "status" command */
float Sim_SinkTemp(uint32_t ch);
float Sim_DutVolts(void);
float Sim_TotalCurrent(void);   /* the model's true current, before any sensor error */
float Sim_AmpHoursUsed(void);
void  Sim_ResetBattery(void);

#endif /* SIM_LOAD_H */
