/**
  ******************************************************************************
  * @file    datalog.c
  * @brief   Serial output to the PC (see datalog.h).
  ******************************************************************************
  */
#include "datalog.h"
#include "settings.h"
#include "measure.h"
#include <stdio.h>

static const char *const mode_short[MODE_COUNT] = { "CC", "CP", "CR", "SWEEP", "PROFILE", "THERMAL" };

static uint32_t last_log_ms;
static uint8_t last_rate = 0xFFU;

static void data_header(void)
{
  printf("DATA,t_ms,state,mode,V,I,I1,I2,I3,P,T_sink,T_s1,T_s2,T_s3,Tj_est,T_mcu,I_target,I_cmd,trim,dac_V,fan_pct,output,fault\r\n");
}

void Log_Banner(bool settings_loaded, bool encoder_ok)
{
  printf("\r\n# E-load firmware v%s (%s load)\r\n", ELOAD_FW_VERSION,
         ELOAD_SIMULATION ? "SIMULATED" : "real");
  printf("# settings: %s, encoder: %s, toggle: %s\r\n",
         settings_loaded ? "loaded from flash" : "defaults", encoder_ok ? "found" : "NOT found",
         ELOAD_TOGGLE_FITTED ? "fitted" : "not fitted (always ON)");
  printf("# type 'help' for console commands\r\n");
}

void Log_Task(const CtrlStatus *cs, const char *state, uint32_t now)
{
  const Settings *s = Settings_Get();
  uint32_t period;

  if (s->log_rate != last_rate)
  {
    last_rate = s->log_rate;
    if (s->log_rate != LOG_OFF)
    {
      data_header();
    }
  }
  if (s->log_rate == LOG_OFF)
  {
    return;
  }
  period = (s->log_rate == LOG_10HZ) ? 100U : 1000U;
  if ((now - last_log_ms) < period)
  {
    return;
  }
  last_log_ms = now;

  printf("DATA,%lu,%s,%s,%.3f,%.4f,%.4f,%.4f,%.4f,%.3f,%.1f,%.1f,%.1f,%.1f,%.1f,%.1f,%.4f,%.4f,%.4f,%.4f,%.0f,%d,%s\r\n",
         (unsigned long)cs->ms, state, (cs->mode < MODE_COUNT) ? mode_short[cs->mode] : "?", (double)cs->avg.v, (double)cs->avg.i,
         (double)cs->avg.i_ch[0], (double)cs->avg.i_ch[1], (double)cs->avg.i_ch[2], (double)cs->avg.p,
         (double)cs->avg.t_sink, (double)cs->avg.t_sinks[0], (double)cs->avg.t_sinks[1],
         (double)cs->avg.t_sinks[2], (double)cs->tj_est, (double)cs->avg.t_mcu, (double)cs->i_target,
         (double)cs->i_cmd, (double)cs->trim, (double)cs->dac_v, (double)cs->fan_pct,
         cs->output_on ? 1 : 0, Control_FaultName(cs->fault));
}

void Log_Transition(uint32_t ms, const char *from, const char *event, const char *to)
{
  printf("STATE,%lu,%s,%s,%s\r\n", (unsigned long)ms, from, event, to);
}

void Log_DumpResult(const SeqResult *r)
{
  if ((r == NULL) || !r->valid)
  {
    printf("# no result to send\r\n");
    return;
  }
  printf("RESULT,BEGIN,%s,%s,%s,%u,%s\r\n", r->title, r->x_label, r->y_label, (unsigned)r->n,
         r->aborted ? "stopped early" : "complete");
  for (uint16_t k = 0; k < r->n; k++)
  {
    printf("RESULT,%u,%.4f,%.4f,%.4f\r\n", (unsigned)k, (double)r->x[k], (double)r->y[k], (double)r->y2[k]);
  }
  printf("RESULT,FIT,a=%.4f,b=%.5f\r\n", (double)r->fit_a, (double)r->fit_b);
  switch (r->kind)
  {
    case SEQ_SWEEP:
      printf("RESULT,SUMMARY,Voc_V=%.3f,Rint_ohm=%.4f\r\n", (double)r->summary1, (double)r->summary2);
      break;
    case SEQ_PROFILE:
      printf("RESULT,SUMMARY,Ah=%.4f,Wh=%.3f\r\n", (double)r->summary1, (double)r->summary2);
      break;
    case SEQ_THERMAL:
      printf("RESULT,SUMMARY,Rsink_C_per_W=%.3f,max_thermal_W=%.1f\r\n", (double)r->summary1,
             (double)r->summary2);
      break;
    default:
      break;
  }
  printf("RESULT,END\r\n");
}

void Log_Fault(const CtrlStatus *cs)
{
  printf("FAULT,%lu,%s,value=%.4f,channel=%u,V=%.3f,I=%.4f,T_sink=%.1f\r\n", (unsigned long)cs->ms,
         Control_FaultName(cs->fault), (double)cs->fault_value, (unsigned)cs->fault_ch,
         (double)cs->fast.v, (double)cs->fast.i, (double)cs->avg.t_sink);
}

void Log_Zero(void)
{
  printf("# zero offsets: %.2f %.2f %.2f mV (= %.1f %.1f %.1f mA)\r\n",
         (double)(Measure_GetZero(0) * 1000.0f), (double)(Measure_GetZero(1) * 1000.0f),
         (double)(Measure_GetZero(2) * 1000.0f),
         (double)(Measure_GetZero(0) * 1000.0f / (SHUNT_OHMS * IMON_GAIN)),
         (double)(Measure_GetZero(1) * 1000.0f / (SHUNT_OHMS * IMON_GAIN)),
         (double)(Measure_GetZero(2) * 1000.0f / (SHUNT_OHMS * IMON_GAIN)));
}

void Log_Status(const CtrlStatus *cs, const char *state)
{
  const char *tag = cs->cutoff_hit ? " (CUTOFF)" :
                    (cs->dut_limited ? " (DUT LIMIT)" : (cs->limited ? " (LIMITED)" : ""));

  printf("# state %s, mode %s, setpoint %.3f %s, output %s%s, fault: %s\r\n", state,
         Control_ModeName(cs->mode), (double)cs->setpoint, Control_ModeUnit(cs->mode),
         cs->output_on ? "ON" : "off", tag, Control_FaultName(cs->fault));
  printf("# V %.3f  I %.4f (%.4f %.4f %.4f)  P %.2f W\r\n", (double)cs->avg.v, (double)cs->avg.i,
         (double)cs->avg.i_ch[0], (double)cs->avg.i_ch[1], (double)cs->avg.i_ch[2], (double)cs->avg.p);
  printf("# target %.4f  cmd %.4f  trim %+.4f A  DAC %.4f V\r\n", (double)cs->i_target,
         (double)cs->i_cmd, (double)cs->trim, (double)cs->dac_v);
  printf("# heatsinks %.1f %.1f %.1f C\r\n", (double)cs->avg.t_sinks[0], (double)cs->avg.t_sinks[1],
         (double)cs->avg.t_sinks[2]);
  printf("# sink %.1f C (%s)  Tj~%.1f C  MCU %.1f C  fan %.0f%%  VDDA %.3f V  P/ch allowed %.1f W\r\n",
         (double)cs->avg.t_sink, cs->avg.ntc_ok ? "ok" : "BAD", (double)cs->tj_est, (double)cs->avg.t_mcu,
         (double)cs->fan_pct, (double)cs->avg.vdda, (double)cs->p_ch_allowed);
}
