/**
  ******************************************************************************
  * @file    control.c
  * @brief   1 kHz control loop: measurement, protection, regulation, fan.
  ******************************************************************************
  */
#include "control.h"
#include "board.h"
#include "settings.h"
#include "sim_load.h"
#include <string.h>

#define AVG_ALPHA          0.01f    /* display smoothing, ~100 ms */
#define VCTL_ALPHA         0.2f     /* light smoothing of V for CP/CR maths */
#define ZERO_SETTLE_MS     50U
#define ZERO_SAMPLES       500U
#define SETTLED_MS         200U
#define CUTOFF_MS          200U
#define DUT_LIMIT_MS       50U
#define FAN_UPDATE_MS      100U
#define TJ_MARGIN_C        5.0f     /* keep the estimate this far below TJ_MAX */
#define MIN_V_FOR_CP       0.5f

static CtrlStatus st;            /* written here, copied out by Control_GetStatus */
static float v_ctl;
static volatile bool want_output;
static volatile bool zero_request;
static uint32_t zero_count;
static float zero_acc[N_CH];
static uint32_t settled_ms;
static uint16_t cutoff_ms;
static uint16_t dut_limit_ms;
static uint32_t fan_timer;

/* Protection timers: milliseconds each condition has been true */
static uint16_t t_ov, t_oc, t_choc, t_op, t_chop, t_ot, t_tj, t_ntc;
static uint16_t t_reg, t_nocur, t_imbal, t_uncmd;

static const char *const fault_names[FAULT_COUNT] =
{
  [FAULT_NONE]              = "None",
  [FAULT_OVERVOLTAGE]       = "Over-voltage",
  [FAULT_OVERCURRENT]       = "Over-current",
  [FAULT_CH_OVERCURRENT]    = "Channel over-current",
  [FAULT_OVERPOWER]         = "Over-power",
  [FAULT_CH_OVERPOWER]      = "Channel over-power",
  [FAULT_SINK_OVERTEMP]     = "Heatsink over-temp",
  [FAULT_JUNCTION_OVERTEMP] = "MOSFET over-temp",
  [FAULT_TEMP_SENSOR]       = "Temp sensor fault",
  [FAULT_REGULATION]        = "Current too high",
  [FAULT_NO_CURRENT]        = "No current flowing",
  [FAULT_IMBALANCE]         = "Channel imbalance",
  [FAULT_UNCOMMANDED]       = "Current while off",
};

static const char *const mode_names[MODE_COUNT] =
{
  [MODE_CC]      = "Constant Current",
  [MODE_CP]      = "Constant Power",
  [MODE_CR]      = "Constant Resistance",
  [MODE_SWEEP]   = "I-V Sweep",
  [MODE_PROFILE] = "Load Profile",
  [MODE_THERMAL] = "Thermal Test",
};

static const char *const mode_units[MODE_COUNT] =
{
  [MODE_CC] = "A", [MODE_CP] = "W", [MODE_CR] = "ohm",
  [MODE_SWEEP] = "A", [MODE_PROFILE] = "A", [MODE_THERMAL] = "W",
};

const char *Control_FaultName(FaultCode f)
{
  return (f < FAULT_COUNT) ? fault_names[f] : "?";
}

const char *Control_ModeName(LoadMode m)
{
  return (m < MODE_COUNT) ? mode_names[m] : "?";
}

const char *Control_ModeUnit(LoadMode m)
{
  return (m < MODE_COUNT) ? mode_units[m] : "";
}

static float clampf(float v, float lo, float hi)
{
  return (v < lo) ? lo : ((v > hi) ? hi : v);
}

static float absf(float v)
{
  return (v < 0.0f) ? -v : v;
}

/* True once `cond` has held for `limit_ms` consecutive ticks */
static bool persist(bool cond, uint16_t *timer, uint16_t limit_ms)
{
  if (!cond)
  {
    *timer = 0;
    return false;
  }
  if (*timer < 0xFFFFU)
  {
    (*timer)++;
  }
  return *timer >= limit_ms;
}

static void reset_protection_timers(void)
{
  t_ov = t_oc = t_choc = t_op = t_chop = t_ot = t_tj = t_ntc = 0;
  t_reg = t_nocur = t_imbal = t_uncmd = 0;
}

static void output_off_now(void)
{
  Board_KillOutput();
  want_output = false;
  st.output_on = false;
  st.i_cmd = 0.0f;
  st.trim = 0.0f;
  st.dac_v = 0.0f;
  settled_ms = 0;
}

static void trip(FaultCode code, float value, uint8_t ch)
{
  output_off_now();
  if (st.fault == FAULT_NONE)
  {
    st.fault = code;
    st.fault_value = value;
    st.fault_ch = ch;
  }
  Seq_Abort();
}

void Control_Init(void)
{
  memset(&st, 0, sizeof(st));
  st.mode = MODE_CC;
  st.setpoint = 0.0f;
  want_output = false;
  reset_protection_timers();
}

void Control_GetStatus(CtrlStatus *s)
{
  __disable_irq();
  *s = st;
  __enable_irq();
}

void Control_SetMode(LoadMode mode, float setpoint)
{
  __disable_irq();
  st.mode = mode;
  st.setpoint = setpoint;
  __enable_irq();
}

void Control_SetSetpoint(float setpoint)
{
  st.setpoint = setpoint;   /* single 32-bit write: no need to block interrupts */
}

void Control_SetOutput(bool on)
{
  __disable_irq();
  if (on && (st.fault == FAULT_NONE))
  {
    want_output = true;
    st.cutoff_hit = false;
  }
  else
  {
    output_off_now();
  }
  __enable_irq();
}

void Control_EmergencyOff(void)
{
  uint32_t primask = __get_PRIMASK();

  __disable_irq();
  output_off_now();
  Seq_Abort();
  __set_PRIMASK(primask);
}

void Control_StartZero(void)
{
  __disable_irq();
  output_off_now();
  zero_count = 0;
  for (uint32_t k = 0; k < N_CH; k++)
  {
    zero_acc[k] = 0.0f;
  }
  zero_request = true;
  st.zeroing = true;
  __enable_irq();
}

bool Control_ZeroBusy(void)
{
  return st.zeroing;
}

FaultCode Control_Fault(void)
{
  return st.fault;
}

void Control_ClearFault(void)
{
  __disable_irq();
  st.fault = FAULT_NONE;
  st.fault_value = 0.0f;
  st.fault_ch = 0;
  reset_protection_timers();
  __enable_irq();
}

/* ---- Pieces of the tick -------------------------------------------------- */

static void filter_measurements(void)
{
  st.avg.v += AVG_ALPHA * (st.fast.v - st.avg.v);
  for (uint32_t k = 0; k < N_CH; k++)
  {
    st.avg.i_ch[k] += AVG_ALPHA * (st.fast.i_ch[k] - st.avg.i_ch[k]);
  }
  st.avg.i += AVG_ALPHA * (st.fast.i - st.avg.i);
  st.avg.p += AVG_ALPHA * (st.fast.p - st.avg.p);
  if (st.fast.ntc_ok)
  {
    /* Start from the first good reading instead of creeping up from 0 */
    float hot = -273.0f;
    for (uint32_t k = 0; k < N_CH; k++)
    {
      st.avg.t_sinks[k] = st.avg.ntc_ok ? (st.avg.t_sinks[k] + AVG_ALPHA * (st.fast.t_sinks[k] - st.avg.t_sinks[k]))
                                        : st.fast.t_sinks[k];
      if (st.avg.t_sinks[k] > hot)
      {
        hot = st.avg.t_sinks[k];
        st.avg.hottest = (uint8_t)(k + 1U);
      }
    }
    st.avg.t_sink = hot;
  }
  st.avg.ntc_ok = st.fast.ntc_ok;
  st.avg.ntc_bad = st.fast.ntc_bad;
  st.avg.t_mcu += AVG_ALPHA * (st.fast.t_mcu - st.avg.t_mcu);
  st.avg.vdda = st.fast.vdda;
  v_ctl += VCTL_ALPHA * (st.fast.v - v_ctl);
}

static void zero_tick(const BoardAnalog *a)
{
  zero_count++;
  if (zero_count <= ZERO_SETTLE_MS)
  {
    return;   /* let the current decay after the output went off */
  }
  for (uint32_t k = 0; k < N_CH; k++)
  {
    zero_acc[k] += a->imon[k];
  }
  if (zero_count >= (ZERO_SETTLE_MS + ZERO_SAMPLES))
  {
    float z[N_CH];
    for (uint32_t k = 0; k < N_CH; k++)
    {
      z[k] = zero_acc[k] / (float)ZERO_SAMPLES;
    }
    Measure_SetZero(z);
    zero_request = false;
    st.zeroing = false;
  }
}

static float max_channel_power(const Meas *m)
{
  float pmax = 0.0f;

  for (uint32_t k = 0; k < N_CH; k++)
  {
    float p = m->v * m->i_ch[k];
    if (p > pmax)
    {
      pmax = p;
    }
  }
  return pmax;
}

/* Hottest MOSFET junction: each channel's own heatsink plus its own power
   times the junction-to-heatsink thermal resistance */
static float junction_estimate(const Meas *m)
{
  float tj = -273.0f;

  for (uint32_t k = 0; k < N_CH; k++)
  {
    float t = m->t_sinks[k] + (m->v * m->i_ch[k] * THETA_JC_CS);
    if (t > tj)
    {
      tj = t;
    }
  }
  return tj;
}

static void protect(void)
{
  const Settings *s = Settings_Get();
  const Meas *f = &st.fast;
  const Meas *a = &st.avg;
  bool on = st.output_on;
  bool settled = on && (settled_ms >= SETTLED_MS);
  float p_ch = max_channel_power(f);

  if (persist(f->v > V_TRIP, &t_ov, OV_TRIP_MS))
  {
    trip(FAULT_OVERVOLTAGE, f->v, 0);
    return;
  }
  if (persist(f->i > (I_MAX * 1.1f), &t_oc, OC_TRIP_MS))
  {
    trip(FAULT_OVERCURRENT, f->i, 0);
    return;
  }
  {
    uint8_t worst = 0;
    for (uint32_t k = 0; k < N_CH; k++)
    {
      if (f->i_ch[k] > I_CH_TRIP)
      {
        worst = (uint8_t)(k + 1U);
      }
    }
    if (persist(worst != 0U, &t_choc, OC_TRIP_MS))
    {
      trip(FAULT_CH_OVERCURRENT, f->i_ch[worst - 1U], worst);
      return;
    }
  }
  if (persist(f->p > (s->p_limit_w * 1.1f), &t_op, OP_TRIP_MS))
  {
    trip(FAULT_OVERPOWER, f->p, 0);
    return;
  }
  if (persist(p_ch > (P_CH_MAX * 1.15f), &t_chop, OP_TRIP_MS))
  {
    trip(FAULT_CH_OVERPOWER, p_ch, 0);
    return;
  }

#if ELOAD_NTC_CODE_INCL
  if (persist(!f->ntc_ok, &t_ntc, OT_TRIP_MS))
  {
    trip(FAULT_TEMP_SENSOR, 0.0f, f->ntc_bad);
    return;
  }
  if (persist(f->ntc_ok && (f->t_sink > T_SINK_TRIP_C), &t_ot, OT_TRIP_MS))
  {
    trip(FAULT_SINK_OVERTEMP, f->t_sink, f->hottest);
    return;
  }
  if (persist(f->ntc_ok && (st.tj_est > TJ_MAX_C), &t_tj, OT_TRIP_MS))
  {
    trip(FAULT_JUNCTION_OVERTEMP, st.tj_est, 0);
    return;
  }
#endif

  /* Current flowing while LOAD_EN is low means the hardware is not obeying */
  if (persist(!Board_GetLoadEnable() && (f->i > UNCMD_CURRENT_A), &t_uncmd, UNCMD_TRIP_MS))
  {
    trip(FAULT_UNCOMMANDED, f->i, 0);
    return;
  }

  /* More current than asked for: a shorted MOSFET or runaway loop */
  if (persist(settled && (f->i > ((st.i_cmd * 1.1f) + REG_MARGIN_A)), &t_reg, REG_TRIP_MS))
  {
    trip(FAULT_REGULATION, f->i, 0);
    return;
  }

  /* Voltage is there but the current isn't: open channel, blown fuse */
  if (persist(settled && (st.i_cmd > 0.1f) && (a->v > 2.0f) && (a->i < (0.5f * st.i_cmd)),
              &t_nocur, NOCUR_TRIP_MS))
  {
    trip(FAULT_NO_CURRENT, a->i, 0);
    return;
  }

  /* Channels should share equally; one far off its share is broken.
     Blame the channel furthest from its share (when one dies, the others
     carry extra, so they are off too, but by less). */
  {
    uint8_t bad = 0;
    float share = a->i / (float)N_CH;
    float worst = IMBAL_MARGIN_A + (0.1f * share);
    if (settled && (a->i > 0.3f))
    {
      for (uint32_t k = 0; k < N_CH; k++)
      {
        float off = absf(a->i_ch[k] - share);
        if (off > worst)
        {
          worst = off;
          bad = (uint8_t)(k + 1U);
        }
      }
    }
    if (persist(bad != 0U, &t_imbal, IMBAL_TRIP_MS))
    {
      trip(FAULT_IMBALANCE, a->i_ch[bad - 1U], bad);
      return;
    }
  }
}

/* Current the active mode or sequence wants, before limits */
static float mode_target(void)
{
  SeqRequest rq;
  float v = (v_ctl > MIN_V_FOR_CP) ? v_ctl : MIN_V_FOR_CP;

  Seq_Tick(&st.fast, &st.avg, (st.i_cmd == st.i_target), &rq);
  if (rq.active)
  {
    return rq.is_power ? (rq.value / v) : rq.value;
  }
  switch (st.mode)
  {
    case MODE_CC: return st.setpoint;
    case MODE_CP: return st.setpoint / v;
    case MODE_CR: return (st.setpoint > 0.1f) ? (v_ctl / st.setpoint) : 0.0f;
    default:      return 0.0f;   /* sequence modes draw nothing unless running */
  }
}

/* Cut the target back to the current, power and thermal limits */
static float apply_limits(float target)
{
  const Settings *s = Settings_Get();
  float v = (v_ctl > MIN_V_FOR_CP) ? v_ctl : MIN_V_FOR_CP;
  float limit = I_MAX;
  float p_ch_allowed = P_CH_MAX;

#if ELOAD_NTC_CODE_INCL
  if (st.fast.ntc_ok)
  {
    /* Hottest the junction may get, minus what the heatsink already is,
       divided by the junction-to-sink resistance = watts allowed per MOSFET */
    float thermal = (TJ_MAX_C - TJ_MARGIN_C - st.avg.t_sink) / THETA_JC_CS;
    if (thermal < p_ch_allowed)
    {
      p_ch_allowed = (thermal > 0.0f) ? thermal : 0.0f;
    }
  }
#endif
  st.p_ch_allowed = p_ch_allowed;

  if ((s->p_limit_w / v) < limit)
  {
    limit = s->p_limit_w / v;
  }
  if (((p_ch_allowed * (float)N_CH) / v) < limit)
  {
    limit = (p_ch_allowed * (float)N_CH) / v;
  }
  st.limited = target > limit;
  return clampf(target, 0.0f, limit);
}

static void regulate(void)
{
  const Settings *s = Settings_Get();
  float target;
  float step = SLEW_A_PER_S * CTRL_DT_S;
  float dac_amps;

  if (!want_output || (st.fault != FAULT_NONE) || st.zeroing)
  {
    if (st.output_on || Board_GetLoadEnable())
    {
      output_off_now();
    }
    st.i_target = 0.0f;
    if (Seq_Running())
    {
      Seq_OutputStopped(false);
    }
    return;
  }

  /* Under-voltage cutoff (battery discharge, or a supply sagging too far) */
  if ((s->uv_cutoff_v > 0.0f) && st.output_on &&
      persist(st.avg.v < s->uv_cutoff_v, &cutoff_ms, CUTOFF_MS))
  {
    output_off_now();
    st.cutoff_hit = true;
    Seq_OutputStopped(true);
    return;
  }

  st.output_on = true;
  target = apply_limits(mode_target());
  if (!Seq_Running() && ((st.mode == MODE_SWEEP) || (st.mode == MODE_PROFILE) || (st.mode == MODE_THERMAL)))
  {
    target = 0.0f;   /* sequence finished: hold at zero until the app turns us off */
  }
  st.i_target = target;

  /* Ramp towards the target instead of jumping */
  if (st.i_cmd < (target - step))
  {
    st.i_cmd += step;
  }
  else if (st.i_cmd > (target + step))
  {
    st.i_cmd -= step;
  }
  else
  {
    st.i_cmd = target;
  }
  settled_ms = (absf(target - st.i_cmd) < 0.005f) ? (settled_ms + 1U) : 0U;

  /* Is the DUT failing to keep up? (voltage collapsed, current short) */
  st.dut_limited = persist((st.i_cmd > 0.05f) && (st.fast.v < MIN_V_FOR_CP) &&
                           (st.fast.i < (0.8f * st.i_cmd)), &dut_limit_ms, DUT_LIMIT_MS);

  /* Trim: integrate the error between commanded and measured current to
     cancel divider, DAC and shunt errors. Frozen when it can't help. */
  if (s->trim_on && (st.i_cmd > 0.02f) && !st.dut_limited && (st.avg.v > V_PRESENT_V))
  {
    st.trim += TRIM_KI * (st.i_cmd - st.fast.i) * CTRL_DT_S;
    st.trim = clampf(st.trim, -TRIM_LIMIT_A, TRIM_LIMIT_A);
  }
  else if (st.i_cmd <= 0.02f)
  {
    st.trim = 0.0f;
  }

  dac_amps = st.i_cmd + st.trim;
  if (dac_amps < 0.0f)
  {
    dac_amps = 0.0f;
  }
  st.dac_v = dac_amps * DAC_V_PER_A;
  Board_SetDacVolts(st.dac_v);
  Board_SetLoadEnable(true);
}

static void fan_control(void)
{
  const Settings *s = Settings_Get();
  float duty;

  if (++fan_timer < FAN_UPDATE_MS)
  {
    return;
  }
  fan_timer = 0;

#if !ELOAD_FAN_FITTED
  /* No fan driver: the fan is wired straight to +12 V and always runs */
  (void)s;
  duty = 100.0f;
#else
  if ((s->fan_mode == FAN_MAX) || (st.fault != FAULT_NONE))
  {
    duty = 100.0f;
  }
#if ELOAD_NTC_CODE_INCL
  else if (!st.avg.ntc_ok)
  {
    duty = 100.0f;
  }
  else if (st.avg.t_sink <= FAN_START_C)
  {
    duty = st.output_on ? FAN_MIN_PCT : 0.0f;
  }
  else
  {
    duty = FAN_MIN_PCT + ((100.0f - FAN_MIN_PCT) * (st.avg.t_sink - FAN_START_C) / (FAN_FULL_C - FAN_START_C));
  }
#else
  else
  {
    /* No temperature: run on power instead */
    duty = st.output_on ? (FAN_MIN_PCT + ((100.0f - FAN_MIN_PCT) * st.avg.p / P_MAX)) : 0.0f;
  }
#endif
#endif /* ELOAD_FAN_FITTED */
  Board_SetFanPercent(duty);
  st.fan_pct = Board_GetFanPercent();
}

/* ---- The tick ------------------------------------------------------------- */
void Control_Tick(void)
{
  BoardAnalog a;

#if ELOAD_SIMULATION
  Sim_Step(CTRL_DT_S);
#endif
  Board_ReadAnalog(&a);
  st.ms++;

  Measure_Convert(&a, &st.fast);
  filter_measurements();
  st.tj_est = junction_estimate(&st.avg);

  if (st.zeroing)
  {
    zero_tick(&a);
  }

  protect();
  regulate();
  fan_control();
  Seq_GetStatus(&st.seq);
}
