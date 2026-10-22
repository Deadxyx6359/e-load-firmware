/**
  ******************************************************************************
  * @file    sim_load.c
  * @brief   Software model of the e-load hardware (see sim_load.h).
  ******************************************************************************
  */
#include "sim_load.h"
#include "eload_config.h"
#include <math.h>

#define C_INPUT_F         100e-6f    /* CB1 across the DUT terminals */
#define R_DIVIDER_OHMS    100.9e3f   /* R24 + R29 */
#define R_MIN_PATH_OHMS   0.05f      /* MOSFET fully on + wiring, per channel */
#define SINK_HEAT_CAP_J_C 90.0f      /* ~100 g aluminium heatsink */
#define FAN_COOLING_GAIN  1.5f       /* full fan cuts sink-to-air resistance by 2.5x */
#define LOOP_ALPHA        0.8f       /* op-amp loop response per 1 ms tick */
#define BATTERY_SAG       0.25f      /* voltage lost (fraction of Voc) when empty */

/* Real parts are never identical: each channel gets its own gain error and
   current-monitor offset, and the setpoint divider is 1.5 % off. The
   calibration and the closed-loop trim are there to remove these. */
static const float ch_gain[N_CH]     = { 1.010f, 0.995f, 1.003f };
static const float imon_offset[N_CH] = { 0.0012f, -0.0008f, 0.0005f };   /* volts */
#define SET_DIVIDER_ERROR  0.985f

static SimParams params =
{
  .dut_connected   = false,
  .voc             = 12.0f,
  .rint            = 0.05f,
  .ilimit          = 5.0f,
  .capacity_ah     = 0.0f,
  .t_ambient       = 25.0f,
  .thermal_speedup = 10.0f,
  .short_ch        = 0,
  .open_ch         = 0,
  .ntc             = SIM_NTC_OK,
  .ntc_ch          = 1,
};

static float v_dut;              /* voltage on CB1 / at the terminals */
static float i_ch[N_CH];
static float t_sink[N_CH] = { 25.0f, 25.0f, 25.0f };
static float ah_used;
static uint32_t rng = 0x12345678U;

SimParams *Sim_Params(void)
{
  return &params;
}

/* Small pseudo-random noise in [-1, 1] (xorshift) */
static float noise(void)
{
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return ((float)(rng & 0xFFFFU) / 32768.0f) - 1.0f;
}

void Sim_Step(float dt)
{
  float set_in = Board_GetLoadEnable() ? (Board_GetDacVolts() * SET_DIVIDER_ERROR / SET_DIVIDER) : 0.0f;
  float want[N_CH];
  float want_total = 0.0f;
  float i_total = 0.0f;
  float voc = params.voc;
  float r_sa = THETA_SA / (1.0f + FAN_COOLING_GAIN * Board_GetFanPercent() / 100.0f);

  if ((params.capacity_ah > 0.0f) && params.dut_connected)
  {
    float used = ah_used / params.capacity_ah;
    voc *= 1.0f - BATTERY_SAG * ((used > 1.0f) ? 1.0f : used);
    if (used >= 1.0f)
    {
      voc *= 0.2f;   /* flat battery */
    }
  }

  /* What each channel's control loop is trying to draw */
  for (uint32_t k = 0; k < N_CH; k++)
  {
    want[k] = (set_in / SHUNT_OHMS) * ch_gain[k];
    if (params.open_ch == (k + 1U))
    {
      want[k] = 0.0f;
    }
    if (params.short_ch == (k + 1U))
    {
      want[k] = 1e6f;   /* shorted MOSFET: limited only by the circuit */
    }
    /* Unplugged: a MOSFET can only pass what the input capacitor's voltage
       pushes through it (V / R_path) */
    if (!params.dut_connected)
    {
      float path_max = v_dut / (SHUNT_OHMS + R_MIN_PATH_OHMS);
      if (want[k] > path_max)
      {
        want[k] = path_max;
      }
    }
    want_total += want[k];
  }

  if (params.dut_connected)
  {
    /* Source with internal resistance and a current limit */
    float rint = (params.rint > 0.001f) ? params.rint : 0.001f;
    /* Lowest resistance the load can present: all three MOSFETs fully on,
       each in series with its shunt */
    float r_load_min = (SHUNT_OHMS + R_MIN_PATH_OHMS) / (float)N_CH;
    float i_avail = params.ilimit;
    if ((voc / (rint + r_load_min)) < i_avail)
    {
      i_avail = voc / (rint + r_load_min);
    }
    if (want_total <= i_avail)
    {
      i_total = want_total;
      v_dut = voc - (i_total * rint);
    }
    else
    {
      /* The load asks for more than the supply can give. Like a real bench
         supply in constant-current mode, the supply holds its limit and its
         voltage settles where the fully-on MOSFETs pass exactly that current
         (one steady operating point, not a new guess every tick) */
      i_total = i_avail;
      v_dut = i_total * r_load_min;
    }
    ah_used += i_total * dt / 3600.0f;
  }
  else
  {
    /* Only the input capacitor is left; the load and the divider drain it */
    i_total = want_total;
    v_dut -= ((i_total + (v_dut / R_DIVIDER_OHMS)) / C_INPUT_F) * dt;
    if (v_dut < 0.0f)
    {
      v_dut = 0.0f;
    }
  }

  /* Share the actual current in the same proportions as the demand, then let
     each loop settle towards it */
  for (uint32_t k = 0; k < N_CH; k++)
  {
    float target = (want_total > 0.0f) ? (i_total * want[k] / want_total) : 0.0f;
    i_ch[k] += LOOP_ALPHA * (target - i_ch[k]);
    if (i_ch[k] < 0.0f)
    {
      i_ch[k] = 0.0f;
    }
  }

  /* Heatsinks: MOSFET power in, heat out to the air through the sink */
  for (uint32_t k = 0; k < N_CH; k++)
  {
    float vds = v_dut - (i_ch[k] * SHUNT_OHMS);
    float p = (vds > 0.0f) ? (vds * i_ch[k]) : 0.0f;
    float flow_out = (t_sink[k] - params.t_ambient) / r_sa;
    t_sink[k] += ((p - flow_out) / SINK_HEAT_CAP_J_C) * dt * params.thermal_speedup;
  }
}

void Sim_OverrideAnalog(BoardAnalog *a)
{
  float vmax = a->vdda;

  a->vmon = (v_dut * VMON_RATIO) + (0.0004f * noise());

  for (uint32_t k = 0; k < N_CH; k++)
  {
    float v = (i_ch[k] * SHUNT_OHMS * IMON_GAIN) + imon_offset[k] + (0.0003f * noise());
    a->imon[k] = (v < 0.0f) ? 0.0f : ((v > vmax) ? vmax : v);
  }
  if (a->vmon > vmax)
  {
    a->vmon = vmax;
  }
  if (a->vmon < 0.0f)
  {
    a->vmon = 0.0f;
  }

  /* One NTC per heatsink, each at the bottom of a divider fed from 3V3 */
  for (uint32_t k = 0; k < N_CH; k++)
  {
    float t_k = t_sink[k] + 273.15f;
    float r = NTC_R25 * expf(NTC_BETA * ((1.0f / t_k) - (1.0f / 298.15f)));

    a->ntc[k] = vmax * r / (NTC_R_FIXED + r);
    if ((params.ntc != SIM_NTC_OK) && (params.ntc_ch == (k + 1U)))
    {
      a->ntc[k] = (params.ntc == SIM_NTC_OPEN) ? vmax : 0.0f;
    }
  }
}

float Sim_SinkTemp(uint32_t ch)
{
  return (ch < N_CH) ? t_sink[ch] : 0.0f;
}

float Sim_DutVolts(void)
{
  return v_dut;
}

float Sim_TotalCurrent(void)
{
  float i = 0.0f;

  for (uint32_t k = 0; k < N_CH; k++)
  {
    i += i_ch[k];
  }
  return i;
}

float Sim_AmpHoursUsed(void)
{
  return ah_used;
}

void Sim_ResetBattery(void)
{
  ah_used = 0.0f;
}
