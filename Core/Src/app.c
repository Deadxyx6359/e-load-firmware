/**
  ******************************************************************************
  * @file    app.c
  * @brief   State machine, input handling and screen scheduling (see app.h).
  *
  * Structure (same as concept/state_machine.py):
  *   next_state()  the transition table: (state, event) -> new state
  *   on_enter()    what happens when a state starts
  *   on_exit()     clean-up when a state ends
  *   handle_input()  what the panel buttons do in each state
  *   check_conditions()  events that come from the hardware and timers
  ******************************************************************************
  */
#include "app.h"
#include "board.h"
#include "settings.h"
#include "sim_load.h"
#include "screens.h"
#include "datalog.h"
#include "console.h"
#include <stdio.h>
#include <string.h>

extern IWDG_HandleTypeDef hiwdg;

#define BOOT_SPLASH_MS     1500U
#define CAL_MIN_MS         800U
#define ZERO_WARN_V        0.05f    /* IMON reading > 25 mA with the load off */
#define POWER_DEBOUNCE_MS  50U
#define RESTART_DEBOUNCE_MS 200U
#define GONE_CURRENT_A     0.02f

/* Menu: the six modes, then these */
enum
{
  MENU_SETTINGS = MODE_COUNT,
  MENU_SHUTDOWN,
  MENU_COUNT
};

/* Action rows in the parameter editor */
enum
{
  ACT_START = 1,
  ACT_REZERO,
  ACT_RESET_CAL,
  ACT_DEFAULTS,
  ACT_BACK
};

static const char *const state_names[ST_COUNT] =
{
  "BOOT", "CALIBRATE", "MENU", "SETUP", "SETTINGS", "WAIT_FOR_LOAD",
  "RUNNING", "SAMPLING", "SHOW_GRAPH", "FAULT", "SHUTDOWN",
};

static const char *const event_names[EV_COUNT] =
{
  "NONE", "BOOT_DONE", "CAL_DONE", "SELECT_MODE", "OPEN_SETTINGS", "CONFIRM",
  "EXIT", "LOAD_CONNECTED", "LOAD_DISCONNECTED", "SAMPLE", "SWEEP_DONE",
  "SEQ_DONE", "REZERO", "FAULT", "FAULT_CLEARED", "POWER_OFF",
};

static AppContext ctx;
static I2C_HandleTypeDef *enc_i2c;
static uint32_t enc_retry_ms;
/* Key presses from the serial console, handled one per pass of App_Task */
#define INJECT_QUEUE   16U
static AnoEvents inject_q[INJECT_QUEUE];
static uint8_t inject_head, inject_tail;
static AppEvent posted = EV_NONE;
static uint32_t state_start_ms;
static uint32_t last_draw_ms;
static bool redraw;
static uint32_t last_sample_count;

/* "held for N ms" timers for the hardware conditions */
static uint32_t load_since, gone_since, switch_since;

static Param params[16];
static uint8_t n_params;
static uint8_t sim_dut;

const char *App_StateName(AppState s)
{
  return (s < ST_COUNT) ? state_names[s] : "?";
}

const char *App_EventName(AppEvent e)
{
  return (e < EV_COUNT) ? event_names[e] : "?";
}

const AppContext *App_Context(void)
{
  return &ctx;
}

static bool manual_mode(LoadMode m)
{
  return (m == MODE_CC) || (m == MODE_CP) || (m == MODE_CR);
}

/* ---- Transition table ----------------------------------------------------- */
static AppState next_state(AppState s, AppEvent e)
{
  /* Valid from (almost) every state */
  if ((e == EV_POWER_OFF) && (s != ST_SHUTDOWN))
  {
    return ST_SHUTDOWN;
  }
  if ((e == EV_FAULT) && (s != ST_BOOT) && (s != ST_FAULT) && (s != ST_SHUTDOWN))
  {
    return ST_FAULT;
  }

  switch (s)
  {
    case ST_BOOT:
      if (e == EV_BOOT_DONE)         { return ST_CALIBRATE; }
      break;
    case ST_CALIBRATE:
      if (e == EV_CAL_DONE)          { return ST_MENU; }
      break;
    case ST_MENU:
      if (e == EV_SELECT_MODE)       { return ST_SETUP; }
      if (e == EV_OPEN_SETTINGS)     { return ST_SETTINGS; }
      break;
    case ST_SETTINGS:
      if (e == EV_EXIT)              { return ST_MENU; }
      if (e == EV_REZERO)            { return ST_CALIBRATE; }
      break;
    case ST_SETUP:
      if (e == EV_CONFIRM)           { return ST_WAIT_FOR_LOAD; }
      if (e == EV_EXIT)              { return ST_MENU; }
      break;
    case ST_WAIT_FOR_LOAD:
      /* The sweep mode goes straight to sampling; the others run first */
      if (e == EV_LOAD_CONNECTED)    { return (ctx.mode == MODE_SWEEP) ? ST_SAMPLING : ST_RUNNING; }
      if (e == EV_EXIT)              { return ST_MENU; }
      break;
    case ST_RUNNING:
      if (e == EV_SAMPLE)            { return ST_SAMPLING; }
      if (e == EV_SEQ_DONE)          { return ST_SHOW_GRAPH; }
      if (e == EV_EXIT)              { return ST_MENU; }
      if (e == EV_LOAD_DISCONNECTED) { return ST_CALIBRATE; }
      break;
    case ST_SAMPLING:
      if (e == EV_SWEEP_DONE)        { return ST_SHOW_GRAPH; }
      if (e == EV_EXIT)              { return manual_mode(ctx.mode) ? ST_RUNNING : ST_MENU; }
      if (e == EV_LOAD_DISCONNECTED) { return ST_CALIBRATE; }
      break;
    case ST_SHOW_GRAPH:
      /* Output is off while the graph is up, so unplugging is ignored here */
      if (e == EV_EXIT)              { return manual_mode(ctx.mode) ? ST_RUNNING : ST_MENU; }
      break;
    case ST_FAULT:
      if (e == EV_FAULT_CLEARED)     { return ST_CALIBRATE; }
      break;
    case ST_SHUTDOWN:
    default:
      break;
  }
  return s;   /* any other event is ignored */
}

/* ---- Parameter lists -------------------------------------------------------- */
static const char *name_log(uint8_t i)    { static const char *const n[] = { "Off", "1 Hz", "10 Hz" }; return (i < 3U) ? n[i] : "?"; }
#if ELOAD_FAN_FITTED
static const char *name_fan(uint8_t i)    { return (i == FAN_MAX) ? "Max" : "Auto"; }
#endif
static const char *name_onoff(uint8_t i)  { return (i != 0U) ? "On" : "Off"; }
static const char *name_dut(uint8_t i)    { return (i != 0U) ? "Connected" : "Removed"; }

static void add_param(const char *label, ParamKind kind, void *value, float min, float max,
                      float step, uint8_t decimals, const char *unit, UI_ChoiceFn choice, uint8_t action)
{
  if (n_params < (sizeof(params) / sizeof(params[0])))
  {
    Param *p = &params[n_params++];
    p->label = label;
    p->kind = kind;
    p->value = value;
    p->min = min;
    p->max = max;
    p->step = step;
    p->decimals = decimals;
    p->unit = unit;
    p->choice = choice;
    p->action = action;
  }
}

#define ADD_FLOAT(l, v, mn, mx, st, d, u)  add_param((l), PARAM_FLOAT, (v), (mn), (mx), (st), (d), (u), NULL, 0)
#define ADD_U16(l, v, mn, mx, st, u)       add_param((l), PARAM_U16, (v), (mn), (mx), (st), 0, (u), NULL, 0)
#define ADD_CHOICE(l, v, count, fn)        add_param((l), PARAM_CHOICE, (v), 0.0f, (float)((count) - 1), 1.0f, 0, "", (fn), 0)
#define ADD_ACTION(l, id)                  add_param((l), PARAM_ACTION, NULL, 0.0f, 0.0f, 0.0f, 0, "", NULL, (id))

static void build_setup_params(LoadMode m)
{
  Settings *s = Settings_Get();

  n_params = 0;
  switch (m)
  {
    case MODE_CC:
      ADD_FLOAT("Current", &s->cc_amps, 0.0f, I_MAX, 0.1f, 3, "A");
      break;
    case MODE_CP:
      ADD_FLOAT("Power", &s->cp_watts, 0.0f, P_MAX, 1.0f, 1, "W");
      break;
    case MODE_CR:
      ADD_FLOAT("Resistance", &s->cr_ohms, 0.5f, 1000.0f, 1.0f, 1, "ohm");
      break;
    case MODE_SWEEP:
      ADD_FLOAT("Start current", &s->sweep_start_a, 0.0f, I_MAX, 0.1f, 2, "A");
      ADD_FLOAT("Stop current", &s->sweep_stop_a, 0.0f, I_MAX, 0.1f, 2, "A");
      ADD_U16("Points", &s->sweep_points, 2.0f, (float)SEQ_MAX_POINTS, 1.0f, "");
      ADD_U16("Dwell per point", &s->sweep_dwell_ms, 20.0f, 5000.0f, 10.0f, "ms");
      break;
    case MODE_PROFILE:
      ADD_CHOICE("Profile", &s->profile_id, Seq_ProfileCount(), Seq_ProfileName);
      ADD_FLOAT("Peak current", &s->profile_peak_a, 0.0f, I_MAX, 0.1f, 2, "A");
      ADD_U16("Repeats", &s->profile_repeats, 1.0f, 100.0f, 1.0f, "");
      ADD_FLOAT("UV cutoff", &s->uv_cutoff_v, 0.0f, V_MAX, 0.1f, 2, "V");
      break;
    case MODE_THERMAL:
      ADD_FLOAT("First power", &s->therm_start_w, 1.0f, P_MAX, 1.0f, 1, "W");
      ADD_FLOAT("Power step", &s->therm_step_w, 1.0f, P_MAX, 1.0f, 1, "W");
      ADD_FLOAT("Last power", &s->therm_max_w, 1.0f, P_MAX, 1.0f, 1, "W");
      ADD_U16("Min hold", &s->therm_min_hold_s, 10.0f, 1800.0f, 10.0f, "s");
      break;
    default:
      break;
  }
  ADD_ACTION("Start  >", ACT_START);
  ParamEditor_Init(&ctx.editor, params, n_params);
}

static void build_settings_params(void)
{
  Settings *s = Settings_Get();

  n_params = 0;
  ADD_FLOAT("UV cutoff", &s->uv_cutoff_v, 0.0f, V_MAX, 0.1f, 2, "V");
  ADD_FLOAT("Power limit", &s->p_limit_w, 1.0f, P_MAX, 1.0f, 0, "W");
  ADD_CHOICE("Serial log", &s->log_rate, LOG_RATE_COUNT, name_log);
#if ELOAD_FAN_FITTED
  ADD_CHOICE("Fan", &s->fan_mode, FAN_MODE_COUNT, name_fan);
#endif
  ADD_CHOICE("Current trim", &s->trim_on, 2U, name_onoff);
#if ELOAD_SIMULATION
  {
    SimParams *sp = Sim_Params();
    sim_dut = sp->dut_connected ? 1U : 0U;
    ADD_CHOICE("Sim DUT", &sim_dut, 2U, name_dut);
    ADD_FLOAT("Sim voltage", &sp->voc, 0.0f, 30.0f, 1.0f, 2, "V");
    ADD_FLOAT("Sim resistance", &sp->rint, 0.001f, 10.0f, 0.01f, 3, "ohm");
    ADD_FLOAT("Sim I limit", &sp->ilimit, 0.1f, 10.0f, 0.1f, 2, "A");
    ADD_FLOAT("Sim battery", &sp->capacity_ah, 0.0f, 10.0f, 0.1f, 2, "Ah");
  }
#endif
  ADD_ACTION("Re-zero sensors", ACT_REZERO);
  ADD_ACTION("Reset calibration", ACT_RESET_CAL);
  ADD_ACTION("Restore defaults", ACT_DEFAULTS);
  ADD_ACTION("Back", ACT_BACK);
  ParamEditor_Init(&ctx.editor, params, n_params);
}

/* ---- Entering and leaving states ------------------------------------------ */
static float *mode_value(LoadMode m)
{
  Settings *s = Settings_Get();

  switch (m)
  {
    case MODE_CC: return &s->cc_amps;
    case MODE_CP: return &s->cp_watts;
    case MODE_CR: return &s->cr_ohms;
    default:      return NULL;
  }
}

static void start_running(void)
{
  const Settings *s = Settings_Get();

  switch (ctx.mode)
  {
    case MODE_CC:
    case MODE_CP:
    case MODE_CR:
      Control_SetMode(ctx.mode, *mode_value(ctx.mode));
      Control_SetOutput(true);
      break;
    case MODE_PROFILE:
      Control_SetMode(MODE_PROFILE, 0.0f);
      Control_SetOutput(true);
      Seq_StartProfile(s->profile_id, s->profile_peak_a, s->profile_repeats);
      break;
    case MODE_THERMAL:
      Control_SetMode(MODE_THERMAL, 0.0f);
      Control_SetOutput(true);
      Seq_StartThermal(s->therm_start_w, s->therm_step_w, s->therm_max_w, s->therm_min_hold_s);
      break;
    default:
      break;
  }
}

static void on_enter(AppState s)
{
  const Settings *set = Settings_Get();

  switch (s)
  {
    case ST_CALIBRATE:
      Seq_Abort();
      Seq_Acknowledge();
      Control_StartZero();          /* turns the output off first */
      break;

    case ST_MENU:
      Control_SetOutput(false);
      Seq_Abort();
      Seq_Acknowledge();
      (void)Settings_Save();        /* output is off, so writing flash is safe */
      break;

    case ST_SETUP:
      build_setup_params(ctx.mode);
      break;

    case ST_SETTINGS:
      build_settings_params();
      break;

    case ST_WAIT_FOR_LOAD:
      Control_SetOutput(false);
      Control_SetMode(ctx.mode, manual_mode(ctx.mode) ? *mode_value(ctx.mode) : 0.0f);
      load_since = 0;
      break;

    case ST_RUNNING:
      gone_since = 0;
      if (ctx.mode == MODE_CC)
      {
        ctx.adjust_step = 0.01f;
      }
      else
      {
        ctx.adjust_step = 1.0f;
      }
      start_running();
      break;

    case ST_SAMPLING:
      gone_since = 0;
      Control_SetOutput(true);
      Seq_StartSweep(set->sweep_start_a, set->sweep_stop_a, set->sweep_points, set->sweep_dwell_ms);
      break;

    case ST_SHOW_GRAPH:
      Control_SetOutput(false);
      Seq_Acknowledge();
      ctx.graph_alt = false;
      Log_DumpResult(Seq_Result());
      break;

    case ST_FAULT:
      Control_SetOutput(false);
      Log_Fault(&ctx.cs);
      break;

    case ST_SHUTDOWN:
      Control_EmergencyOff();
      ctx.settings_saved = Settings_Save();
      switch_since = 0;
      break;

    case ST_BOOT:
    default:
      break;
  }
}

static void on_exit(AppState s, AppEvent e)
{
  /* Leaving a running test any way other than finishing it stops the test
     and throws away the partial result */
  if (((s == ST_RUNNING) || (s == ST_SAMPLING)) &&
      (e != EV_SWEEP_DONE) && (e != EV_SEQ_DONE) && (e != EV_SAMPLE))
  {
    Seq_Abort();
    Seq_Acknowledge();
  }
}

static void dispatch(AppEvent e)
{
  AppState from = ctx.state;
  AppState to = next_state(from, e);

  if (to == from)
  {
    return;
  }
  on_exit(from, e);
  ctx.state = to;
  state_start_ms = HAL_GetTick();
  ctx.state_ms = 0;
  redraw = true;
  Log_Transition(state_start_ms, App_StateName(from), App_EventName(e), App_StateName(to));
  on_enter(to);
}

void App_PostEvent(AppEvent ev)
{
  posted = ev;
}

/* ---- Panel input -------------------------------------------------------------- */
static void adjust_setpoint(int32_t clicks)
{
  float *v = mode_value(ctx.mode);
  float lo = (ctx.mode == MODE_CR) ? 0.5f : 0.0f;
  float hi = (ctx.mode == MODE_CC) ? I_MAX : ((ctx.mode == MODE_CP) ? Settings_Get()->p_limit_w : 1000.0f);

  if (v == NULL)
  {
    return;
  }
  *v += (float)clicks * ctx.adjust_step;
  *v = (*v < lo) ? lo : ((*v > hi) ? hi : *v);
  Control_SetSetpoint(*v);
}

static void handle_input(const AnoEvents *ev)
{
  bool back = ((ev->pressed & ANO_BIT(ANO_LEFT)) != 0U) || ev->select_long;
  bool changed = false;
  uint8_t r;

  switch (ctx.state)
  {
    case ST_MENU:
    {
      int32_t move = ev->wheel;
      if ((ev->pressed & ANO_BIT(ANO_UP)) != 0U)   { move--; }
      if ((ev->pressed & ANO_BIT(ANO_DOWN)) != 0U) { move++; }
      if (move != 0)
      {
        UI_ListMove(&ctx.menu_sel, &ctx.menu_top, MENU_COUNT, move);
        redraw = true;
      }
      if (ev->select_short || ((ev->pressed & ANO_BIT(ANO_RIGHT)) != 0U))
      {
        if (ctx.menu_sel < MODE_COUNT)
        {
          ctx.mode = (LoadMode)ctx.menu_sel;
          dispatch(EV_SELECT_MODE);
        }
        else if (ctx.menu_sel == MENU_SETTINGS)
        {
          dispatch(EV_OPEN_SETTINGS);
        }
        else
        {
          dispatch(EV_POWER_OFF);
        }
      }
      break;
    }

    case ST_SETUP:
      r = ParamEditor_Handle(&ctx.editor, ev, &changed);
      if (r == ACT_START)       { dispatch(EV_CONFIRM); }
      else if (r == PARAM_EXIT) { dispatch(EV_EXIT); }
      redraw = true;
      break;

    case ST_SETTINGS:
      r = ParamEditor_Handle(&ctx.editor, ev, &changed);
#if ELOAD_SIMULATION
      if (changed)
      {
        Sim_Params()->dut_connected = (sim_dut != 0U);
      }
#endif
      if (r == ACT_REZERO)
      {
        dispatch(EV_REZERO);
      }
      else if (r == ACT_RESET_CAL)
      {
        Settings *s = Settings_Get();
        s->v_gain = 1.0f;
        s->v_offset = 0.0f;
        for (uint32_t k = 0; k < N_CH; k++)
        {
          s->i_gain[k] = 1.0f;
        }
        Console_Message("Calibration reset to 1.0");
      }
      else if (r == ACT_DEFAULTS)
      {
        Settings_SetDefaults(Settings_Get());
        Console_Message("Settings restored to defaults");
      }
      else if ((r == ACT_BACK) || (r == PARAM_EXIT))
      {
        dispatch(EV_EXIT);
      }
      redraw = true;
      break;

    case ST_WAIT_FOR_LOAD:
      if (back) { dispatch(EV_EXIT); }
      break;

    case ST_RUNNING:
      if (manual_mode(ctx.mode))
      {
        if (ev->wheel != 0)
        {
          adjust_setpoint(ev->wheel);
          redraw = true;
        }
        if (((ev->pressed & ANO_BIT(ANO_UP)) != 0U) && (ctx.adjust_step < 99.0f))
        {
          ctx.adjust_step *= 10.0f;
          redraw = true;
        }
        if (((ev->pressed & ANO_BIT(ANO_DOWN)) != 0U) && (ctx.adjust_step > 0.0011f))
        {
          ctx.adjust_step /= 10.0f;
          redraw = true;
        }
        if (ev->select_short)
        {
          Control_SetOutput(!ctx.cs.output_on);   /* pause / resume */
          redraw = true;
        }
        if ((ev->pressed & ANO_BIT(ANO_RIGHT)) != 0U)
        {
          dispatch(EV_SAMPLE);
          break;
        }
      }
      if (back) { dispatch(EV_EXIT); }
      break;

    case ST_SAMPLING:
      if (back) { dispatch(EV_EXIT); }
      break;

    case ST_SHOW_GRAPH:
      if ((ev->pressed & (ANO_BIT(ANO_UP) | ANO_BIT(ANO_DOWN))) != 0U)
      {
        ctx.graph_alt = !ctx.graph_alt;   /* the other measured series */
        redraw = true;
      }
      if ((ev->pressed & ANO_BIT(ANO_RIGHT)) != 0U)
      {
        Log_DumpResult(Seq_Result());
      }
      if (back || ev->select_short) { dispatch(EV_EXIT); }
      break;

    case ST_FAULT:
#if !ELOAD_TOGGLE_FITTED
      if (ev->select_long)
      {
        Control_ClearFault();
        dispatch(EV_FAULT_CLEARED);
      }
#endif
      break;

    case ST_SHUTDOWN:
#if !ELOAD_TOGGLE_FITTED
      if (ev->select_long)
      {
        NVIC_SystemReset();
      }
#endif
      break;

    case ST_BOOT:
    case ST_CALIBRATE:
    default:
      break;   /* input ignored while booting and calibrating */
  }
}

/* ---- Events from hardware and timers --------------------------------------- */

/* True once cond has held for ms (since is 0 while cond is false) */
static bool held(bool cond, uint32_t *since, uint32_t ms, uint32_t now)
{
  if (!cond)
  {
    *since = 0;
    return false;
  }
  if (*since == 0U)
  {
    *since = (now == 0U) ? 1U : now;
  }
  return (now - *since) >= ms;
}

static void check_conditions(uint32_t now)
{
  const CtrlStatus *cs = &ctx.cs;

  if ((cs->fault != FAULT_NONE) && (ctx.state != ST_FAULT) && (ctx.state != ST_SHUTDOWN) &&
      (ctx.state != ST_BOOT))
  {
    dispatch(EV_FAULT);
    return;
  }

#if ELOAD_TOGGLE_FITTED
  if (ctx.state == ST_SHUTDOWN)
  {
    /* Toggle back ON: start again from BOOT (also clears a fault) */
    if (held(Board_PowerSwitchOn(), &switch_since, RESTART_DEBOUNCE_MS, now))
    {
      NVIC_SystemReset();
    }
    return;
  }
  if (held(!Board_PowerSwitchOn(), &switch_since, POWER_DEBOUNCE_MS, now))
  {
    dispatch(EV_POWER_OFF);
    return;
  }
#endif

  switch (ctx.state)
  {
    case ST_BOOT:
      if (ctx.state_ms >= BOOT_SPLASH_MS)
      {
        dispatch(EV_BOOT_DONE);
      }
      break;

    case ST_CALIBRATE:
      if (!Control_ZeroBusy() && (ctx.state_ms >= CAL_MIN_MS))
      {
        ctx.zero_warning = false;
        for (uint32_t k = 0; k < N_CH; k++)
        {
          if (Measure_GetZero(k) > ZERO_WARN_V)
          {
            ctx.zero_warning = true;
          }
        }
        Log_Zero();
        dispatch(EV_CAL_DONE);
      }
      break;

    case ST_WAIT_FOR_LOAD:
      if (held(cs->avg.v > V_PRESENT_V, &load_since, LOAD_DETECT_MS, now))
      {
        dispatch(EV_LOAD_CONNECTED);
      }
      break;

    case ST_RUNNING:
    case ST_SAMPLING:
      if (held((cs->avg.v < V_PRESENT_V) && (cs->avg.i < GONE_CURRENT_A), &gone_since, DISCONNECT_MS, now))
      {
        dispatch(EV_LOAD_DISCONNECTED);
        break;
      }
      if ((cs->seq.state == SEQ_DONE) || (cs->seq.state == SEQ_ABORTED))
      {
        if (ctx.state == ST_SAMPLING)
        {
          dispatch(EV_SWEEP_DONE);
        }
        else if (!manual_mode(ctx.mode))
        {
          dispatch(EV_SEQ_DONE);
        }
      }
      break;

    default:
      break;
  }
}

/* ---- Encoder ------------------------------------------------------------------ */
static void read_input(AnoEvents *ev, uint32_t now)
{
  memset(ev, 0, sizeof(*ev));

  if (!ctx.encoder_ok)
  {
    if ((now - enc_retry_ms) >= ENCODER_RETRY_MS)
    {
      enc_retry_ms = now;
      HAL_IWDG_Refresh(&hiwdg);
      ctx.encoder_ok = (ANO_Init(enc_i2c) == HAL_OK);
      if (ctx.encoder_ok)
      {
        Console_Message("Encoder connected");
        redraw = true;
      }
    }
  }
  else if (ANO_PollDue())
  {
    if (ANO_Poll(ev) != HAL_OK)
    {
      memset(ev, 0, sizeof(*ev));
      ctx.encoder_ok = false;
      enc_retry_ms = now;
      Console_Message("Encoder lost");
      redraw = true;
    }
  }

  if (inject_tail != inject_head)
  {
    const AnoEvents *in = &inject_q[inject_tail];
    ev->wheel += in->wheel;
    ev->pressed |= in->pressed;
    ev->select_short = ev->select_short || in->select_short;
    ev->select_long = ev->select_long || in->select_long;
    ev->changed = true;
    inject_tail = (uint8_t)((inject_tail + 1U) % INJECT_QUEUE);
  }
}

void App_InjectInput(const AnoEvents *ev)
{
  uint8_t next = (uint8_t)((inject_head + 1U) % INJECT_QUEUE);

  if (next != inject_tail)
  {
    inject_q[inject_head] = *ev;
    inject_head = next;
  }
}

void App_EncoderIrq(void)
{
  ANO_IrqNotify();
}

/* The Nucleo's blue button: emergency output off */
void BSP_PB_Callback(Button_TypeDef Button)
{
  (void)Button;
  Control_EmergencyOff();
}

/* ---- Init and the main task ------------------------------------------------ */
void App_Init(SPI_HandleTypeDef *hspi, I2C_HandleTypeDef *hi2c)
{
  memset(&ctx, 0, sizeof(ctx));
  ctx.state = ST_BOOT;
  ctx.mode = MODE_CC;
  enc_i2c = hi2c;

  __HAL_DBGMCU_FREEZE_IWDG();      /* don't reset while paused in the debugger */

  ctx.settings_loaded = Settings_Load();
  Control_Init();
  Board_Init();                     /* control loop starts ticking here */
  Console_Init();

  UI_Init(hspi);
  state_start_ms = HAL_GetTick();
  Control_GetStatus(&ctx.cs);
  Screens_Draw(&ctx);
  UI_Flush();
  last_draw_ms = HAL_GetTick();

  HAL_IWDG_Refresh(&hiwdg);
  ctx.encoder_ok = (ANO_Init(enc_i2c) == HAL_OK);
  enc_retry_ms = HAL_GetTick();
  HAL_IWDG_Refresh(&hiwdg);

  Log_Banner(ctx.settings_loaded, ctx.encoder_ok);
}

void App_Task(void)
{
  uint32_t now = HAL_GetTick();
  AnoEvents ev;
  bool live;

  Control_GetStatus(&ctx.cs);
  ctx.state_ms = now - state_start_ms;

  Console_Task();
  if (posted != EV_NONE)
  {
    AppEvent e = posted;
    posted = EV_NONE;
    dispatch(e);
  }

  read_input(&ev, now);
  if (ev.changed)
  {
    handle_input(&ev);
  }

  /* Fresh snapshot: the input above may have changed things (e.g. cleared a
     fault), and the checks below must not act on the old picture */
  Control_GetStatus(&ctx.cs);
  ctx.state_ms = now - state_start_ms;
  check_conditions(now);

  /* Screens with live numbers redraw a few times a second; the display
     driver only sends the lines that actually changed */
  live = (ctx.state == ST_CALIBRATE) || (ctx.state == ST_MENU) || (ctx.state == ST_WAIT_FOR_LOAD) ||
         (ctx.state == ST_RUNNING) || (ctx.state == ST_SAMPLING) || (ctx.state == ST_SETTINGS);
  if (redraw || (live && ((now - last_draw_ms) >= UI_LIVE_REFRESH_MS)))
  {
    redraw = false;
    Control_GetStatus(&ctx.cs);
    Screens_Draw(&ctx);
    UI_Flush();
    last_draw_ms = now;
  }
  else if ((now - last_draw_ms) >= UI_VCOM_MS)
  {
    UI_Flush();    /* nothing changed: just toggles VCOM */
    last_draw_ms = now;
  }

  Log_Task(&ctx.cs, App_StateName(ctx.state), now);

  /* Feed the watchdog only while the control interrupt is still running */
  {
    uint32_t n = Board_SampleCount();
    if (n != last_sample_count)
    {
      last_sample_count = n;
      HAL_IWDG_Refresh(&hiwdg);
    }
  }
}
