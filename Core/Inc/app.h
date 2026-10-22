/**
  ******************************************************************************
  * @file    app.h
  * @brief   The e-load's state machine: the C version of the week-6 diagram
  *          (concept/state_machine.py), plus FAULT and SETTINGS.
  *
  *   BOOT -> CALIBRATE -> MENU -> SETUP -> WAIT_FOR_LOAD -> RUNNING
  *   RUNNING -> SAMPLING (I-V sweep) -> SHOW_GRAPH -> RUNNING
  *   EXIT goes back one level; load disconnected -> CALIBRATE;
  *   protection trip -> FAULT; POWER_OFF from anywhere -> SHUTDOWN
  ******************************************************************************
  */
#ifndef APP_H
#define APP_H

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "control.h"
#include "ui.h"

typedef enum
{
  ST_BOOT = 0,       /* load settings from flash, splash screen */
  ST_CALIBRATE,      /* output off, zero the current monitors, input ignored */
  ST_MENU,           /* pick a mode, Settings or Shut down */
  ST_SETUP,          /* set the chosen mode's values, then Start */
  ST_SETTINGS,       /* limits, logging, fan, calibration, simulation */
  ST_WAIT_FOR_LOAD,  /* "connect the DUT": waits for its voltage */
  ST_RUNNING,        /* live readout; manual modes adjust live; profile/thermal run here */
  ST_SAMPLING,       /* I-V sweep in progress */
  ST_SHOW_GRAPH,     /* result graph (sweep, profile or thermal test) */
  ST_FAULT,          /* protection tripped: output off until cleared */
  ST_SHUTDOWN,       /* settings saved, output off, "safe to unplug" (final) */
  ST_COUNT
} AppState;

typedef enum
{
  EV_NONE = 0,
  EV_BOOT_DONE,          /* firmware: settings loaded */
  EV_CAL_DONE,           /* firmware: zero offsets measured */
  EV_SELECT_MODE,        /* panel: a mode chosen in MENU */
  EV_OPEN_SETTINGS,      /* panel */
  EV_CONFIRM,            /* panel: Start in SETUP */
  EV_EXIT,               /* panel: back one level */
  EV_LOAD_CONNECTED,     /* e-load: DUT voltage present */
  EV_LOAD_DISCONNECTED,  /* e-load: voltage and current gone */
  EV_SAMPLE,             /* panel: start an I-V sweep from RUNNING */
  EV_SWEEP_DONE,         /* firmware: sweep finished (or stopped early) */
  EV_SEQ_DONE,           /* firmware: profile / thermal test finished */
  EV_REZERO,             /* panel: re-run CALIBRATE from Settings */
  EV_FAULT,              /* firmware: protection tripped */
  EV_FAULT_CLEARED,      /* panel: fault acknowledged */
  EV_POWER_OFF,          /* toggle OFF, or Shut down from the menu */
  EV_COUNT
} AppEvent;

/* Everything the screens need to draw the current state */
typedef struct
{
  AppState state;
  LoadMode mode;
  CtrlStatus cs;          /* latest control-loop snapshot */
  bool encoder_ok;
  uint16_t menu_sel;
  uint16_t menu_top;
  ParamEditor editor;
  float adjust_step;      /* RUNNING: how much one wheel click changes the setpoint */
  uint32_t state_ms;      /* time spent in the current state */
  bool settings_loaded;   /* false = defaults (nothing valid in flash) */
  bool settings_saved;    /* SHUTDOWN: did the save work */
  bool zero_warning;      /* CALIBRATE found a large offset */
  bool graph_alt;         /* SHOW_GRAPH: plotting the second series (UP/DOWN) */
} AppContext;

void App_Init(SPI_HandleTypeDef *hspi, I2C_HandleTypeDef *hi2c);

/* Call continuously from main's while(1); never blocks for long */
void App_Task(void);

/* Input from somewhere other than the encoder (serial console) */
void App_InjectInput(const AnoEvents *ev);
void App_PostEvent(AppEvent ev);

/* Called from HAL_GPIO_EXTI_Callback when the encoder's INT pin falls */
void App_EncoderIrq(void);

const char *App_StateName(AppState s);
const char *App_EventName(AppEvent e);
const AppContext *App_Context(void);

#endif /* APP_H */
