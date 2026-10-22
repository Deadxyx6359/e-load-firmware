/**
  ******************************************************************************
  * @file    sequencer.h
  * @brief   The automatic tests. Each runs inside the 1 kHz control tick and
  *          tells the controller what to draw, step by step:
  *
  *   I-V sweep    : steps the current from start to stop, records V and I at
  *                  each step (the DUT's I-V curve), fits V = Voc - I x Rint
  *   Load profile : a timed list of current steps and ramps (or a constant
  *                  discharge until the under-voltage cutoff), records V(t)
  *   Thermal test : holds increasing power levels until the heatsink settles,
  *                  fits heatsink temperature vs power to get the heatsink's
  *                  thermal resistance and the maximum safe power
  ******************************************************************************
  */
#ifndef SEQUENCER_H
#define SEQUENCER_H

#include <stdbool.h>
#include <stdint.h>
#include "measure.h"

typedef enum
{
  SEQ_NONE = 0,
  SEQ_SWEEP,
  SEQ_PROFILE,
  SEQ_THERMAL
} SeqKind;

typedef enum
{
  SEQ_IDLE = 0,
  SEQ_RUNNING,
  SEQ_DONE,       /* finished normally: results ready */
  SEQ_ABORTED     /* stopped early (fault, exit, DUT collapsed): partial results */
} SeqState;

/* What the sequencer wants the controller to do this tick */
typedef struct
{
  bool active;        /* false = sequencer is not driving the load */
  bool is_power;      /* value is watts (thermal test) instead of amps */
  float value;
} SeqRequest;

typedef struct
{
  SeqKind kind;
  SeqState state;
  uint16_t step;          /* 1-based step being run */
  uint16_t steps;         /* total steps (0 = open-ended) */
  uint32_t step_ms;       /* time spent in this step */
  uint32_t elapsed_ms;    /* time since start */
  float target;           /* A or W being requested */
  float slope_c_per_min;  /* thermal test: heatsink warming rate */
} SeqStatus;

typedef struct
{
  SeqKind kind;
  bool valid;
  bool aborted;
  const char *title;
  const char *x_label;
  const char *y_label;
  const char *y2_label;       /* name of the y2 series (UP/DOWN on the graph) */
  uint16_t n;
  float x[SEQ_MAX_POINTS];
  float y[SEQ_MAX_POINTS];
  float y2[SEQ_MAX_POINTS];   /* sweep: power; profile: current; thermal: power per sink */
  /* Least-squares line y = fit_a + fit_b * x */
  float fit_a;
  float fit_b;
  /* Sweep: Voc, Rint.  Profile: Ah, Wh.  Thermal: R_sink (C/W), max safe W */
  float summary1;
  float summary2;
} SeqResult;

void Seq_StartSweep(float i_start, float i_stop, uint16_t points, uint16_t dwell_ms);
void Seq_StartProfile(uint8_t profile_id, float peak_a, uint16_t repeats);
void Seq_StartThermal(float p_start, float p_step, float p_max, uint16_t min_hold_s);

/* Stop now (keeps the points collected so far) */
void Seq_Abort(void);

/* The controller calls this when the output stopped for its own reasons
   (under-voltage cutoff): a discharge profile counts that as finished */
void Seq_OutputStopped(bool by_cutoff);

/* Called by the control tick; fills in what to draw. `ramp_done` is true
   when the controller's ramp has reached the last requested value. */
void Seq_Tick(const Meas *fast, const Meas *avg, bool ramp_done, SeqRequest *req);

bool Seq_Running(void);
void Seq_GetStatus(SeqStatus *s);
void Seq_Acknowledge(void);   /* DONE/ABORTED -> IDLE once the app has seen it */
const SeqResult *Seq_Result(void);

uint8_t Seq_ProfileCount(void);
const char *Seq_ProfileName(uint8_t id);

#endif /* SEQUENCER_H */
