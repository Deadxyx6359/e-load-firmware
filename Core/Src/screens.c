/**
  ******************************************************************************
  * @file    screens.c
  * @brief   One drawing function per state (see screens.h).
  ******************************************************************************
  */
#include "screens.h"
#include "settings.h"
#include <stdio.h>
#include <string.h>

/* Short status for the right side of the title bar */
static const char *title_status(const AppContext *c)
{
  static char buf[24];

  if (!c->encoder_ok)
  {
    return "NO ENCODER";
  }
  snprintf(buf, sizeof(buf), "%.1fV %.0fC", (double)c->cs.avg.v, (double)c->cs.avg.t_sink);
  return buf;
}

static void draw_boot(const AppContext *c)
{
  UI_TextCentered(40, 6, "E-LOAD");
  UI_TextCentered(100, 2, "Power Systems Group 1");
  UI_TextCentered(124, 2, "Electronic DC Load");
  UI_TextCentered(156, 2, "Firmware v" ELOAD_FW_VERSION);
#if ELOAD_SIMULATION
  UI_TextInverted(122, 186, 2, "SIMULATED LOAD");
#endif
  UI_TextCentered(214, 1, c->settings_loaded ? "Settings loaded from flash" : "No saved settings: using defaults");
}

static void draw_calibrate(const AppContext *c)
{
  UI_Title("Calibrating", NULL);
  UI_TextCentered(50, 3, "Zeroing sensors");
  UI_TextCentered(90, 2, "Output is off. Input ignored.");
  UI_ProgressBar(50, 130, 300, 24, (float)c->state_ms / 800.0f);
}

static void menu_label(uint16_t index, char *buf, uint32_t len)
{
  if (index < MODE_COUNT)
  {
    snprintf(buf, len, "%s", Control_ModeName((LoadMode)index));
  }
  else if (index == MODE_COUNT)
  {
    snprintf(buf, len, "Settings");
  }
  else
  {
    snprintf(buf, len, "Shut down");
  }
}

static void draw_menu(const AppContext *c)
{
  UI_Title("Select mode", title_status(c));
  UI_List(menu_label, MODE_COUNT + 2U, c->menu_sel, c->menu_top);
  UI_Footer(c->zero_warning ? "! Large sensor offset at zero" : "Wheel:move  SEL:open");
}

static void draw_editor(const AppContext *c, const char *title)
{
  UI_Title(title, NULL);
  ParamEditor_Draw(&c->editor);
  if (c->editor.editing)
  {
    char hint[40];
    snprintf(hint, sizeof(hint), "Whl:change U/D:step %g SEL:ok", (double)c->editor.step);
    UI_Footer(hint);
  }
  else
  {
    UI_Footer("Wheel:move  SEL:edit  L:back");
  }
}

static void draw_wait(const AppContext *c)
{
  UI_Title(Control_ModeName(c->mode), title_status(c));
  UI_TextCentered(60, 3, "Connect the DUT");
  UI_Printf(60, 120, 2, "DUT voltage: %.2f V", (double)c->cs.avg.v);
#if ELOAD_SIMULATION
  UI_TextCentered(160, 1, "(simulated: Settings > Sim DUT, or 'sim dut 1')");
#endif
  UI_Footer("L:back");
}

/* Value + unit, e.g. "12.034 V", with sensible decimals */
static void fmt_value(char *buf, uint32_t len, float v, const char *unit)
{
  if (v < 10.0f)
  {
    snprintf(buf, len, "%.3f %s", (double)v, unit);
  }
  else if (v < 100.0f)
  {
    snprintf(buf, len, "%.2f %s", (double)v, unit);
  }
  else
  {
    snprintf(buf, len, "%.1f %s", (double)v, unit);
  }
}

static const char *output_tag(const CtrlStatus *cs)
{
  if (cs->cutoff_hit)  { return "CUTOFF"; }
  if (!cs->output_on)  { return "OFF"; }
  if (cs->dut_limited) { return "DUT LIMIT"; }
  if (cs->limited)     { return "LIMITED"; }
  return "ON";
}

static void draw_live_numbers(const CtrlStatus *cs, uint16_t y)
{
  char buf[24];

  fmt_value(buf, sizeof(buf), cs->avg.v, "V");
  UI_Text(10, y, 4, buf);
  fmt_value(buf, sizeof(buf), (cs->avg.i < 0.0f) ? 0.0f : cs->avg.i, "A");
  UI_Text(10, (uint16_t)(y + 36U), 4, buf);
  fmt_value(buf, sizeof(buf), (cs->avg.p < 0.0f) ? 0.0f : cs->avg.p, "W");
  UI_Text(10, (uint16_t)(y + 72U), 3, buf);
}

static void draw_details(const CtrlStatus *cs, uint16_t y)
{
  UI_Printf(10, y, 2, "Ch %.2f %.2f %.2f A", (double)cs->avg.i_ch[0], (double)cs->avg.i_ch[1],
            (double)cs->avg.i_ch[2]);
  if (cs->avg.ntc_ok)
  {
#if N_NTC > 1
    UI_Printf(10, (uint16_t)(y + 20U), 2, "Sink %.0f/%.0f/%.0fC Tj~%.0fC", (double)cs->avg.t_sinks[0],
              (double)cs->avg.t_sinks[1], (double)cs->avg.t_sinks[2], (double)cs->tj_est);
#else
    UI_Printf(10, (uint16_t)(y + 20U), 2, "Sink %.0fC Tj~%.0fC Fan %.0f%%", (double)cs->avg.t_sink,
              (double)cs->tj_est, (double)cs->fan_pct);
#endif
  }
  else
  {
    UI_Printf(10, (uint16_t)(y + 20U), 2, "Sink: no sensor  Fan %.0f%%", (double)cs->fan_pct);
  }
}

static void draw_running_manual(const AppContext *c)
{
  const CtrlStatus *cs = &c->cs;
  char set[24];

  UI_Title(Control_ModeName(c->mode), output_tag(cs));
  draw_live_numbers(cs, 34);

  fmt_value(set, sizeof(set), cs->setpoint, Control_ModeUnit(c->mode));
  UI_Printf(250, 112, 2, "Set");
  UI_Text(250, 132, 2, set);
  UI_Printf(250, 40, 2, "Step %g", (double)c->adjust_step);

  draw_details(cs, 156);
  UI_Footer("Whl:set SEL:on/off R:I-V L:menu");
}

static void draw_running_sequence(const AppContext *c)
{
  const CtrlStatus *cs = &c->cs;
  char right[24];

  snprintf(right, sizeof(right), "Step %u/%u", (unsigned)cs->seq.step, (unsigned)cs->seq.steps);
  UI_Title(Control_ModeName(c->mode), right);
  draw_live_numbers(cs, 34);

  if (c->mode == MODE_THERMAL)
  {
    UI_Printf(250, 40, 2, "Target");
    UI_Printf(250, 60, 2, "%.0f W", (double)cs->seq.target);
    UI_Printf(250, 90, 2, "Hold %lus", (unsigned long)(cs->seq.step_ms / 1000U));
    UI_Printf(250, 112, 2, "%+.1fC/min", (double)cs->seq.slope_c_per_min);
  }
  else
  {
    UI_Printf(250, 40, 2, "Target");
    UI_Printf(250, 60, 2, "%.2f A", (double)cs->seq.target);
    UI_Printf(250, 90, 2, "t %.0fs", (double)((float)cs->seq.elapsed_ms / 1000.0f));
  }
  UI_ProgressBar(250, 136, 140, 14, (cs->seq.steps > 0U) ? ((float)(cs->seq.step - 1U) / (float)cs->seq.steps) : 0.0f);
  draw_details(cs, 156);
  UI_Footer("L or hold SEL: stop");
}

static void draw_sampling(const AppContext *c)
{
  const CtrlStatus *cs = &c->cs;
  char right[24];

  snprintf(right, sizeof(right), "%u/%u", (unsigned)cs->seq.step, (unsigned)cs->seq.steps);
  UI_Title("I-V sweep", right);
  UI_Printf(10, 34, 2, "%.3f V  %.3f A", (double)cs->avg.v, (double)cs->avg.i);
  UI_ProgressBar(250, 32, 140, 16, (float)(cs->seq.step - 1U) / (float)((cs->seq.steps > 0U) ? cs->seq.steps : 1U));
  UI_Graph(Seq_Result(), 52, 216, false);
  UI_Footer("L or hold SEL: stop");
}

static void draw_graph(const AppContext *c)
{
  const SeqResult *r = Seq_Result();
  char title[32];

  snprintf(title, sizeof(title), "%s%s", r->title, r->aborted ? " (stopped)" : "");
  UI_Title(title, NULL);
  UI_Graph(r, 30, 200, c->graph_alt);
  switch (r->kind)
  {
    case SEQ_SWEEP:
      UI_Printf(10, 202, 2, "Voc %.2fV  Rint %.3f ohm", (double)r->summary1, (double)r->summary2);
      break;
    case SEQ_PROFILE:
      UI_Printf(10, 202, 2, "%.3f Ah   %.2f Wh", (double)r->summary1, (double)r->summary2);
      break;
    case SEQ_THERMAL:
      /* Pth: the power the heatsinks could shed at 40 C ambient (thermal
         limit only; the 75 W rating still applies) */
      UI_Printf(10, 202, 2, "Rsink %.2fC/W  Pth %.0fW", (double)r->summary1, (double)r->summary2);
      break;
    default:
      break;
  }
  UI_Footer("U/D:other plot R:CSV L:back");
}

static void draw_fault(const AppContext *c)
{
  const CtrlStatus *cs = &c->cs;

  UI_Title("FAULT - output off", NULL);
  UI_TextCentered(50, 3, Control_FaultName(cs->fault));
  if (cs->fault_ch != 0U)
  {
    UI_Printf(60, 100, 2, "Channel %u: %.3f", (unsigned)cs->fault_ch, (double)cs->fault_value);
  }
  else
  {
    UI_Printf(60, 100, 2, "Reading: %.3f", (double)cs->fault_value);
  }
  UI_Printf(60, 130, 2, "Now: %.2f V  %.3f A", (double)cs->avg.v, (double)cs->avg.i);
  if (cs->avg.ntc_ok)
  {
    UI_Printf(60, 150, 2, "Heatsinks %.0f/%.0f/%.0f C", (double)cs->avg.t_sinks[0],
              (double)cs->avg.t_sinks[1], (double)cs->avg.t_sinks[2]);
  }
#if ELOAD_TOGGLE_FITTED
  UI_Footer("Toggle OFF then ON to clear");
#else
  UI_Footer("Hold SELECT to clear");
#endif
}

static void draw_shutdown(const AppContext *c)
{
  UI_Title("Shut down", NULL);
  UI_TextCentered(60, 2, c->settings_saved ? "Settings saved" : "Settings NOT saved");
  UI_TextCentered(100, 4, "Safe to");
  UI_TextCentered(140, 4, "unplug");
#if ELOAD_TOGGLE_FITTED
  UI_Footer("Toggle ON to restart");
#else
  UI_Footer("Hold SELECT to restart");
#endif
}

void Screens_Draw(const AppContext *c)
{
  UI_Clear();
  switch (c->state)
  {
    case ST_BOOT:          draw_boot(c);                     break;
    case ST_CALIBRATE:     draw_calibrate(c);                break;
    case ST_MENU:          draw_menu(c);                     break;
    case ST_SETUP:         draw_editor(c, Control_ModeName(c->mode)); break;
    case ST_SETTINGS:      draw_editor(c, "Settings");       break;
    case ST_WAIT_FOR_LOAD: draw_wait(c);                     break;
    case ST_RUNNING:
      if ((c->mode == MODE_PROFILE) || (c->mode == MODE_THERMAL))
      {
        draw_running_sequence(c);
      }
      else
      {
        draw_running_manual(c);
      }
      break;
    case ST_SAMPLING:      draw_sampling(c);                 break;
    case ST_SHOW_GRAPH:    draw_graph(c);                    break;
    case ST_FAULT:         draw_fault(c);                    break;
    case ST_SHUTDOWN:      draw_shutdown(c);                 break;
    default:                                                 break;
  }
}
