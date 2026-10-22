/**
  ******************************************************************************
  * @file    sequencer.c
  * @brief   I-V sweep, load profiles and thermal test (see sequencer.h).
  ******************************************************************************
  */
#include "sequencer.h"
#include "main.h"
#include <stddef.h>

#define SWEEP_COLLAPSE_V     0.5f    /* DUT voltage this low = it can't supply more */
#define PROFILE_REC_START_MS 100U    /* first recording interval */
#define THERM_BASELINE_MS    30000U  /* zero-power step to find ambient */
#define THERM_SAMPLE_MS      10000U  /* heatsink temperature history spacing */
#define THERM_HISTORY        4U      /* 4 samples = 30 s window */
#define THERM_SETTLED_C_MIN  0.5f    /* "settled" = warming slower than this */
#define THERM_MAX_HOLD_MS    (15U * 60U * 1000U)
#define THERM_AVG_MS         10000U  /* average power over the last 10 s of a step */

/* ---- Profiles ------------------------------------------------------------- */
typedef struct
{
  float from;        /* fraction of the peak current at the start of the step */
  float to;          /* ... and at the end (from == to: a flat step) */
  uint32_t ms;       /* 0 = hold until the under-voltage cutoff stops the load */
} ProfileStep;

typedef struct
{
  const char *name;
  const ProfileStep *steps;
  uint8_t count;
} Profile;

static const ProfileStep steps_staircase[] =
{
  { 0.25f, 0.25f, 5000U }, { 0.50f, 0.50f, 5000U }, { 0.75f, 0.75f, 5000U },
  { 1.00f, 1.00f, 5000U }, { 0.00f, 0.00f, 2000U },
};
static const ProfileStep steps_ramp[] =
{
  { 0.0f, 1.0f, 20000U }, { 1.0f, 0.0f, 20000U },
};
static const ProfileStep steps_pulse[] =
{
  { 1.0f, 1.0f, 1000U }, { 0.1f, 0.1f, 1000U }, { 1.0f, 1.0f, 1000U }, { 0.1f, 0.1f, 1000U },
  { 1.0f, 1.0f, 1000U }, { 0.1f, 0.1f, 1000U }, { 1.0f, 1.0f, 1000U }, { 0.1f, 0.1f, 1000U },
};
static const ProfileStep steps_discharge[] =
{
  { 1.0f, 1.0f, 0U },
};

static const Profile profiles[] =
{
  { "Staircase", steps_staircase, (uint8_t)(sizeof(steps_staircase) / sizeof(steps_staircase[0])) },
  { "Ramp",      steps_ramp,      (uint8_t)(sizeof(steps_ramp) / sizeof(steps_ramp[0])) },
  { "Pulse",     steps_pulse,     (uint8_t)(sizeof(steps_pulse) / sizeof(steps_pulse[0])) },
  { "Discharge", steps_discharge, 1U },
};
#define PROFILE_COUNT ((uint8_t)(sizeof(profiles) / sizeof(profiles[0])))

/* ---- State ------------------------------------------------------------------ */
static volatile SeqKind kind;
static volatile SeqState state;
static SeqResult result;
static uint32_t elapsed_ms;
static uint32_t step_ms;
static uint16_t step;
static uint16_t steps;
static float target;

/* sweep */
static float sw_start, sw_stop;
static uint16_t sw_dwell;
static float acc_v, acc_i;
static uint32_t acc_n;

/* profile */
static const Profile *pr;
static float pr_peak;
static uint16_t pr_repeats;
static uint32_t rec_interval, rec_timer;
static float ah, wh;

/* thermal */
static float th_start, th_step, th_max;
static uint32_t th_min_hold;
static float th_hist[THERM_HISTORY];
static uint32_t th_hist_n, th_sample_timer;
static float th_slope;
static float acc_p;

uint8_t Seq_ProfileCount(void)
{
  return PROFILE_COUNT;
}

const char *Seq_ProfileName(uint8_t id)
{
  return (id < PROFILE_COUNT) ? profiles[id].name : "?";
}

/* Least-squares straight line through the result points */
static void fit_line(void)
{
  float sx = 0.0f, sy = 0.0f, sxx = 0.0f, sxy = 0.0f;
  float n = (float)result.n;
  float d;

  result.fit_a = 0.0f;
  result.fit_b = 0.0f;
  if (result.n < 2U)
  {
    return;
  }
  for (uint32_t k = 0; k < result.n; k++)
  {
    sx += result.x[k];
    sy += result.y[k];
    sxx += result.x[k] * result.x[k];
    sxy += result.x[k] * result.y[k];
  }
  d = (n * sxx) - (sx * sx);
  if ((d > -1e-9f) && (d < 1e-9f))
  {
    return;
  }
  result.fit_b = ((n * sxy) - (sx * sy)) / d;
  result.fit_a = (sy - (result.fit_b * sx)) / n;
}

static void add_point(float x, float y, float y2)
{
  if (result.n < SEQ_MAX_POINTS)
  {
    result.x[result.n] = x;
    result.y[result.n] = y;
    result.y2[result.n] = y2;
    result.n++;
  }
}

static void begin(SeqKind k, const char *title, const char *xl, const char *yl, const char *y2l)
{
  result.kind = k;
  result.valid = false;
  result.aborted = false;
  result.title = title;
  result.x_label = xl;
  result.y_label = yl;
  result.y2_label = y2l;
  result.n = 0;
  result.summary1 = 0.0f;
  result.summary2 = 0.0f;
  elapsed_ms = 0;
  step_ms = 0;
  step = 1;
  acc_v = 0.0f;
  acc_i = 0.0f;
  acc_p = 0.0f;
  acc_n = 0;
  kind = k;
  state = SEQ_RUNNING;
}

static void finish(bool aborted)
{
  if (state != SEQ_RUNNING)
  {
    return;
  }
  fit_line();
  switch (kind)
  {
    case SEQ_SWEEP:
      /* V = Voc - I x Rint, so the intercept is Voc and -slope is Rint */
      result.summary1 = result.fit_a;
      result.summary2 = -result.fit_b;
      break;
    case SEQ_PROFILE:
      result.summary1 = ah;
      result.summary2 = wh;
      break;
    case SEQ_THERMAL:
    {
      /* Slope is degrees per watt of TOTAL power; each heatsink gets 1/N */
      float r_sink = result.fit_b * (float)N_CH;
      float per_ch = (r_sink > 0.0f) ? ((TJ_MAX_C - T_AMBIENT_DESIGN_C) / (r_sink + THETA_JC_CS)) : 0.0f;
      result.summary1 = r_sink;
      result.summary2 = per_ch * (float)N_CH;
      break;
    }
    default:
      break;
  }
  result.aborted = aborted;
  result.valid = (result.n > 0U);
  target = 0.0f;
  state = aborted ? SEQ_ABORTED : SEQ_DONE;
}

void Seq_StartSweep(float i_start, float i_stop, uint16_t points, uint16_t dwell_ms)
{
  __disable_irq();
  sw_start = i_start;
  sw_stop = i_stop;
  steps = (points < 2U) ? 2U : ((points > SEQ_MAX_POINTS) ? SEQ_MAX_POINTS : points);
  sw_dwell = (dwell_ms < 20U) ? 20U : dwell_ms;
  target = sw_start;
  begin(SEQ_SWEEP, "I-V curve", "I (A)", "V (V)", "P (W)");
  __enable_irq();
}

void Seq_StartProfile(uint8_t profile_id, float peak_a, uint16_t repeats)
{
  __disable_irq();
  pr = &profiles[(profile_id < PROFILE_COUNT) ? profile_id : 0U];
  pr_peak = peak_a;
  pr_repeats = (repeats == 0U) ? 1U : repeats;
  steps = (uint16_t)(pr->count * pr_repeats);
  rec_interval = PROFILE_REC_START_MS;
  rec_timer = 0;
  ah = 0.0f;
  wh = 0.0f;
  target = pr->steps[0].from * pr_peak;
  begin(SEQ_PROFILE, "Profile", "t (s)", "V (V)", "I (A)");
  __enable_irq();
}

void Seq_StartThermal(float p_start, float p_step, float p_max, uint16_t min_hold_s)
{
  __disable_irq();
  th_start = p_start;
  th_step = (p_step > 0.5f) ? p_step : 0.5f;
  th_max = p_max;
  th_min_hold = (uint32_t)min_hold_s * 1000U;
  /* step 1 is the zero-power baseline, then start, start+step, ... max */
  steps = (uint16_t)(2U + (uint16_t)((th_max - th_start) / th_step));
  th_hist_n = 0;
  th_sample_timer = 0;
  th_slope = 0.0f;
  target = 0.0f;
  begin(SEQ_THERMAL, "Thermal test", "P (W)", "T sink (C)", "P/sink (W)");
  __enable_irq();
}

void Seq_Abort(void)
{
  /* May be called from the main loop or the control interrupt */
  uint32_t primask = __get_PRIMASK();

  __disable_irq();
  finish(true);
  __set_PRIMASK(primask);
}

void Seq_OutputStopped(bool by_cutoff)
{
  /* A discharge step runs until the cutoff, so that is a normal finish */
  bool open_ended = (kind == SEQ_PROFILE) && (pr != NULL) && (pr->count == 1U) && (pr->steps[0].ms == 0U);
  finish(!(by_cutoff && open_ended));
}

bool Seq_Running(void)
{
  return state == SEQ_RUNNING;
}

void Seq_GetStatus(SeqStatus *s)
{
  s->kind = kind;
  s->state = state;
  s->step = step;
  s->steps = steps;
  s->step_ms = step_ms;
  s->elapsed_ms = elapsed_ms;
  s->target = target;
  s->slope_c_per_min = th_slope;
}

void Seq_Acknowledge(void)
{
  if ((state == SEQ_DONE) || (state == SEQ_ABORTED))
  {
    state = SEQ_IDLE;
    kind = SEQ_NONE;
  }
}

const SeqResult *Seq_Result(void)
{
  return &result;
}

/* ---- Per-tick work ---------------------------------------------------------- */
static void sweep_tick(const Meas *fast, bool ramp_done)
{
  /* The dwell only starts once the ramp has arrived (the first step may be
     a long way from where the load was) */
  if (!ramp_done)
  {
    step_ms = 0;
    return;
  }
  /* Settle for the first half of each step, average over the second half */
  if (step_ms >= (sw_dwell / 2U))
  {
    acc_v += fast->v;
    acc_i += fast->i;
    acc_n++;
  }
  if (step_ms < sw_dwell)
  {
    return;
  }

  {
    float v = acc_v / (float)acc_n;
    float i = acc_i / (float)acc_n;
    add_point(i, v, v * i);
    acc_v = 0.0f;
    acc_i = 0.0f;
    acc_n = 0;
    if ((v < SWEEP_COLLAPSE_V) && (result.n > 1U))
    {
      finish(true);      /* the DUT gave up; keep what was measured */
      return;
    }
  }

  if (step >= steps)
  {
    finish(false);
    return;
  }
  step++;
  step_ms = 0;
  target = sw_start + ((sw_stop - sw_start) * (float)(step - 1U) / (float)(steps - 1U));
}

/* Halve the stored points when full so a long run still fits */
static void profile_decimate(void)
{
  uint16_t j = 0;

  for (uint16_t k = 0; k < result.n; k += 2U)
  {
    result.x[j] = result.x[k];
    result.y[j] = result.y[k];
    result.y2[j] = result.y2[k];
    j++;
  }
  result.n = j;
  rec_interval *= 2U;
}

static void profile_tick(const Meas *fast)
{
  const ProfileStep *ps = &pr->steps[(step - 1U) % pr->count];

  ah += fast->i * CTRL_DT_S / 3600.0f;
  wh += fast->p * CTRL_DT_S / 3600.0f;

  rec_timer++;
  if (rec_timer >= rec_interval)
  {
    rec_timer = 0;
    if (result.n >= SEQ_MAX_POINTS)
    {
      profile_decimate();
    }
    add_point((float)elapsed_ms / 1000.0f, fast->v, fast->i);
  }

  if (ps->ms == 0U)
  {
    target = ps->from * pr_peak;   /* held until the cutoff ends it */
    return;
  }
  target = (ps->from + ((ps->to - ps->from) * (float)step_ms / (float)ps->ms)) * pr_peak;
  if (step_ms < ps->ms)
  {
    return;
  }
  if (step >= steps)
  {
    finish(false);
    return;
  }
  step++;
  step_ms = 0;
}

static void thermal_tick(const Meas *fast, const Meas *avg)
{
  bool settled;
  uint32_t hold = (step == 1U) ? THERM_BASELINE_MS : th_min_hold;

  /* Heatsink history every 10 s, for the warming rate */
  th_sample_timer++;
  if (th_sample_timer >= THERM_SAMPLE_MS)
  {
    th_sample_timer = 0;
    for (uint32_t k = THERM_HISTORY - 1U; k > 0U; k--)
    {
      th_hist[k] = th_hist[k - 1U];
    }
    th_hist[0] = avg->t_sink;
    if (th_hist_n < THERM_HISTORY)
    {
      th_hist_n++;
    }
    if (th_hist_n == THERM_HISTORY)
    {
      /* oldest sample is 30 s = 0.5 min ago */
      th_slope = (th_hist[0] - th_hist[THERM_HISTORY - 1U]) / 0.5f;
    }
  }

  /* Average the power over the end of the step */
  if ((step_ms + THERM_AVG_MS) >= hold)
  {
    acc_p += fast->p;
    acc_n++;
  }

  if ((avg->v < SWEEP_COLLAPSE_V) && (step > 1U) && (step_ms > 1000U))
  {
    finish(true);           /* DUT can't supply the power */
    return;
  }

  settled = (th_hist_n == THERM_HISTORY) && (th_slope < THERM_SETTLED_C_MIN) &&
            (th_slope > -THERM_SETTLED_C_MIN);
  if (!(((step_ms >= hold) && (settled || (step == 1U))) || (step_ms >= THERM_MAX_HOLD_MS)))
  {
    return;
  }

  {
    float p = (acc_n > 0U) ? (acc_p / (float)acc_n) : 0.0f;
    add_point(p, avg->t_sink, p / (float)N_CH);
  }
  acc_p = 0.0f;
  acc_n = 0;

  /* Stop before the protection would: this is a measurement, not a stress test */
  if ((step >= steps) || (avg->t_sink >= T_SINK_WARN_C))
  {
    finish(false);
    return;
  }
  step++;
  step_ms = 0;
  th_hist_n = 0;
  th_sample_timer = 0;
  target = th_start + (th_step * (float)(step - 2U));
  if (target > th_max)
  {
    target = th_max;
  }
}

void Seq_Tick(const Meas *fast, const Meas *avg, bool ramp_done, SeqRequest *req)
{
  req->active = false;
  req->is_power = false;
  req->value = 0.0f;

  if (state != SEQ_RUNNING)
  {
    return;
  }

  elapsed_ms++;
  step_ms++;
  switch (kind)
  {
    case SEQ_SWEEP:   sweep_tick(fast, ramp_done); break;
    case SEQ_PROFILE: profile_tick(fast);        break;
    case SEQ_THERMAL: thermal_tick(fast, avg);   break;
    default:          finish(true);              break;
  }

  if (state == SEQ_RUNNING)
  {
    req->active = true;
    req->is_power = (kind == SEQ_THERMAL);
    req->value = target;
  }
}
