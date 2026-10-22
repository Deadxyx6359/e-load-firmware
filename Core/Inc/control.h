/**
  ******************************************************************************
  * @file    control.h
  * @brief   The 1 kHz control loop. Runs in the ADC/DMA interrupt, so it keeps
  *          regulating and protecting even while the main loop is busy
  *          drawing the screen or printing to the serial port.
  *
  *   every 1 ms:  measure -> protect -> target -> limits -> ramp -> trim -> DAC
  *
  *   CC  constant current     I = setpoint
  *   CP  constant power       I = setpoint / V
  *   CR  constant resistance  I = V / setpoint
  *   (sweep, profile and thermal test are driven by sequencer.c)
  ******************************************************************************
  */
#ifndef CONTROL_H
#define CONTROL_H

#include <stdbool.h>
#include <stdint.h>
#include "measure.h"
#include "sequencer.h"

typedef enum
{
  MODE_CC = 0,
  MODE_CP,
  MODE_CR,
  MODE_SWEEP,
  MODE_PROFILE,
  MODE_THERMAL,
  MODE_COUNT
} LoadMode;

typedef enum
{
  FAULT_NONE = 0,
  FAULT_OVERVOLTAGE,
  FAULT_OVERCURRENT,
  FAULT_CH_OVERCURRENT,
  FAULT_OVERPOWER,
  FAULT_CH_OVERPOWER,
  FAULT_SINK_OVERTEMP,
  FAULT_JUNCTION_OVERTEMP,
  FAULT_TEMP_SENSOR,
  FAULT_REGULATION,      /* more current than commanded */
  FAULT_NO_CURRENT,      /* far less current than commanded with voltage present */
  FAULT_IMBALANCE,       /* one channel not sharing (dead MOSFET, blown fuse) */
  FAULT_UNCOMMANDED,     /* current flowing while the output is off */
  FAULT_COUNT
} FaultCode;

/* Everything the UI and the logger need, copied out in one go */
typedef struct
{
  Meas fast;             /* latest 1 ms sample (what protection sees) */
  Meas avg;              /* smoothed (~100 ms) for the display and log */
  LoadMode mode;
  float setpoint;        /* in the mode's unit: A, W or ohms */
  bool output_on;
  float i_target;        /* what the mode asked for, after limits */
  float i_cmd;           /* after the ramp */
  float trim;            /* closed-loop correction, A */
  float dac_v;
  bool limited;          /* target was cut back by a current/power/thermal limit */
  bool dut_limited;      /* DUT voltage collapsed: it cannot supply the current */
  bool cutoff_hit;       /* under-voltage cutoff stopped the output */
  float tj_est;          /* estimated hottest MOSFET junction, C */
  float p_ch_allowed;    /* per-channel power allowed right now, W */
  float fan_pct;
  FaultCode fault;
  float fault_value;     /* the reading that tripped it */
  uint8_t fault_ch;      /* 1-3 for channel faults, else 0 */
  bool zeroing;          /* CALIBRATE is measuring offsets */
  uint32_t ms;           /* control ticks since start */
  SeqStatus seq;
} CtrlStatus;

void Control_Init(void);

/* Called from the ADC "sequence complete" interrupt (board.c) */
void Control_Tick(void);

void Control_GetStatus(CtrlStatus *s);

void Control_SetMode(LoadMode mode, float setpoint);
void Control_SetSetpoint(float setpoint);
void Control_SetOutput(bool on);

/* Output off right now (any context, e.g. the Nucleo's blue button) */
void Control_EmergencyOff(void);

/* CALIBRATE: output off, then average the current monitors to find zero */
void Control_StartZero(void);
bool Control_ZeroBusy(void);

FaultCode Control_Fault(void);
void Control_ClearFault(void);

const char *Control_FaultName(FaultCode f);
const char *Control_ModeName(LoadMode m);
const char *Control_ModeUnit(LoadMode m);

#endif /* CONTROL_H */
