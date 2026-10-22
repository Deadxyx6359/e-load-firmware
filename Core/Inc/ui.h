/**
  ******************************************************************************
  * @file    ui.h
  * @brief   Drawing helpers for the 400 x 240 Sharp display, plus a reusable
  *          parameter editor (every setup screen and Settings use it).
  *
  * Screen layout:
  *   y 0-27    title bar (black, white text), status on the right
  *   y 30-217  content
  *   y 219-239 footer with the button hints
  ******************************************************************************
  */
#ifndef UI_MODULE_H
#define UI_MODULE_H

#include <stdbool.h>
#include <stdint.h>
#include "main.h"
#include "sharp_lcd.h"
#include "ano_input.h"
#include "sequencer.h"

#define UI_W            SHARP_LCD_WIDTH
#define UI_H            SHARP_LCD_HEIGHT
#define UI_TITLE_H      28U
#define UI_CONTENT_Y    32U
#define UI_FOOTER_LINE  219U
#define UI_FOOTER_Y     223U
#define UI_ROW_H        30U
#define UI_ROWS         6U

#define UI_BLACK        SHARP_LCD_BLACK
#define UI_WHITE        SHARP_LCD_WHITE

void UI_Init(SPI_HandleTypeDef *hspi);

void UI_Clear(void);
void UI_Title(const char *left, const char *right);
void UI_Footer(const char *hint);
void UI_Text(uint16_t x, uint16_t y, uint8_t scale, const char *s);
void UI_TextInverted(uint16_t x, uint16_t y, uint8_t scale, const char *s);
void UI_TextCentered(uint16_t y, uint8_t scale, const char *s);
void UI_TextRight(uint16_t right_x, uint16_t y, uint8_t scale, const char *s);
void UI_Printf(uint16_t x, uint16_t y, uint8_t scale, const char *fmt, ...);
void UI_ProgressBar(uint16_t x, uint16_t y, uint16_t w, uint16_t h, float fraction);

/* Scrolling list; label(i) fills buf with row i's text */
typedef void (*UI_LabelFn)(uint16_t index, char *buf, uint32_t len);
void UI_List(UI_LabelFn label, uint16_t count, uint16_t sel, uint16_t top);
void UI_ListMove(uint16_t *sel, uint16_t *top, uint16_t count, int32_t step);

/* Plots a result: auto-scaled axes, points joined by lines, plus the
   least-squares fit for sweeps and thermal tests. alt = plot y2 (sweep:
   power, profile: current, thermal: power per heatsink) instead of y. */
void UI_Graph(const SeqResult *r, uint16_t y_top, uint16_t y_bottom, bool alt);

/* Sends changed lines to the panel (toggles VCOM if nothing changed) */
void UI_Flush(void);

/* ---- Parameter editor ------------------------------------------------------ */
typedef enum
{
  PARAM_FLOAT = 0,   /* float*,   wheel changes by step, UP/DOWN change the step */
  PARAM_U16,         /* uint16_t* */
  PARAM_CHOICE,      /* uint8_t*, wheel cycles through names */
  PARAM_ACTION       /* a button row; SELECT returns its action id */
} ParamKind;

typedef const char *(*UI_ChoiceFn)(uint8_t index);

typedef struct
{
  const char *label;
  ParamKind kind;
  void *value;
  float min;
  float max;
  float step;            /* starting step size */
  uint8_t decimals;
  const char *unit;
  UI_ChoiceFn choice;    /* PARAM_CHOICE: name of each option */
  uint8_t action;        /* PARAM_ACTION: id returned to the caller */
} Param;

typedef struct
{
  const Param *params;
  uint8_t count;
  uint16_t sel;
  uint16_t top;
  bool editing;
  float step;
} ParamEditor;

#define PARAM_NO_ACTION   0xFFU
#define PARAM_EXIT        0xFEU

void ParamEditor_Init(ParamEditor *e, const Param *params, uint8_t count);

/* Handles one batch of input. Returns PARAM_NO_ACTION, PARAM_EXIT (LEFT or
   long SELECT while not editing), or the id of an activated action row.
   Sets *changed when a value was edited. */
uint8_t ParamEditor_Handle(ParamEditor *e, const AnoEvents *ev, bool *changed);

void ParamEditor_Draw(const ParamEditor *e);
void ParamEditor_FormatValue(const Param *p, char *buf, uint32_t len);

#endif /* UI_MODULE_H */
