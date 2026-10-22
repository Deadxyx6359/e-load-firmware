/**
  ******************************************************************************
  * @file    ui.c
  * @brief   Drawing helpers and the parameter editor (see ui.h).
  ******************************************************************************
  */
#include "ui.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#define SCROLLBAR_W   6U
#define CHAR_W(s)     (6U * (uint16_t)(s))

void UI_Init(SPI_HandleTypeDef *hspi)
{
  SharpLCD_Init(hspi);
}

void UI_Clear(void)
{
  SharpLCD_Fill(UI_WHITE);
}

void UI_Text(uint16_t x, uint16_t y, uint8_t scale, const char *s)
{
  SharpLCD_DrawString(x, y, s, UI_BLACK, scale);
}

void UI_TextInverted(uint16_t x, uint16_t y, uint8_t scale, const char *s)
{
  uint16_t w = SharpLCD_TextWidth(s, scale);

  SharpLCD_FillRect((x > 2U) ? (uint16_t)(x - 2U) : 0U, (y > 2U) ? (uint16_t)(y - 2U) : 0U,
                    (uint16_t)(w + 4U), (uint16_t)((7U * scale) + 4U), UI_BLACK);
  SharpLCD_DrawString(x, y, s, UI_WHITE, scale);
}

void UI_TextCentered(uint16_t y, uint8_t scale, const char *s)
{
  uint16_t w = SharpLCD_TextWidth(s, scale);

  SharpLCD_DrawString((w < UI_W) ? (uint16_t)((UI_W - w) / 2U) : 0U, y, s, UI_BLACK, scale);
}

void UI_TextRight(uint16_t right_x, uint16_t y, uint8_t scale, const char *s)
{
  uint16_t w = SharpLCD_TextWidth(s, scale);

  SharpLCD_DrawString((w < right_x) ? (uint16_t)(right_x - w) : 0U, y, s, UI_BLACK, scale);
}

void UI_Printf(uint16_t x, uint16_t y, uint8_t scale, const char *fmt, ...)
{
  char buf[64];
  va_list args;

  va_start(args, fmt);
  (void)vsnprintf(buf, sizeof(buf), fmt, args);
  va_end(args);
  SharpLCD_DrawString(x, y, buf, UI_BLACK, scale);
}

void UI_Title(const char *left, const char *right)
{
  SharpLCD_FillRect(0, 0, UI_W, UI_TITLE_H, UI_BLACK);
  SharpLCD_DrawString(6, 7, left, UI_WHITE, 2);
  if (right != NULL)
  {
    uint16_t w = SharpLCD_TextWidth(right, 2);
    SharpLCD_DrawString((uint16_t)(UI_W - w - 6U), 7, right, UI_WHITE, 2);
  }
}

void UI_Footer(const char *hint)
{
  SharpLCD_FillRect(0, UI_FOOTER_LINE, UI_W, 1, UI_BLACK);
  SharpLCD_DrawString(6, UI_FOOTER_Y, hint, UI_BLACK, 2);
}

void UI_ProgressBar(uint16_t x, uint16_t y, uint16_t w, uint16_t h, float fraction)
{
  uint16_t fill;

  if (fraction < 0.0f)
  {
    fraction = 0.0f;
  }
  if (fraction > 1.0f)
  {
    fraction = 1.0f;
  }
  fill = (uint16_t)((float)(w - 4U) * fraction);
  SharpLCD_DrawRect(x, y, w, h, UI_BLACK);
  SharpLCD_FillRect((uint16_t)(x + 2U), (uint16_t)(y + 2U), fill, (uint16_t)(h - 4U), UI_BLACK);
}

void UI_ListMove(uint16_t *sel, uint16_t *top, uint16_t count, int32_t step)
{
  int32_t s = (int32_t)*sel + step;

  if (count == 0U)
  {
    return;
  }
  if (s < 0)
  {
    s = 0;
  }
  if (s > ((int32_t)count - 1))
  {
    s = (int32_t)count - 1;
  }
  *sel = (uint16_t)s;
  if (*sel < *top)
  {
    *top = *sel;
  }
  else if (*sel >= (uint16_t)(*top + UI_ROWS))
  {
    *top = (uint16_t)(*sel - UI_ROWS + 1U);
  }
}

void UI_List(UI_LabelFn label, uint16_t count, uint16_t sel, uint16_t top)
{
  char buf[40];
  uint16_t row_w = (count > UI_ROWS) ? (uint16_t)(UI_W - SCROLLBAR_W - 4U) : UI_W;

  for (uint16_t row = 0; (row < UI_ROWS) && ((top + row) < count); row++)
  {
    uint16_t idx = (uint16_t)(top + row);
    uint16_t y = (uint16_t)(UI_CONTENT_Y + (row * UI_ROW_H));

    label(idx, buf, sizeof(buf));
    if (idx == sel)
    {
      SharpLCD_FillRect(0, y, row_w, UI_ROW_H - 2U, UI_BLACK);
      SharpLCD_DrawString(10, (uint16_t)(y + 7U), buf, UI_WHITE, 2);
    }
    else
    {
      SharpLCD_DrawString(10, (uint16_t)(y + 7U), buf, UI_BLACK, 2);
    }
  }

  if (count > UI_ROWS)
  {
    uint16_t track_h = UI_ROWS * UI_ROW_H;
    uint16_t thumb_h = (uint16_t)((track_h * UI_ROWS) / count);
    uint16_t thumb_y = (uint16_t)(UI_CONTENT_Y + ((track_h * top) / count));

    SharpLCD_DrawRect(UI_W - SCROLLBAR_W, UI_CONTENT_Y, SCROLLBAR_W, track_h, UI_BLACK);
    SharpLCD_FillRect(UI_W - SCROLLBAR_W, thumb_y, SCROLLBAR_W, thumb_h, UI_BLACK);
  }
}

/* ---- Graph ------------------------------------------------------------------ */

/* Rounds a range up to a "nice" axis size: 1, 2, 2.5, 3, 4, 5, 6, 8 x 10^n */
static float nice_ceil(float v)
{
  float mag = 1.0f;

  if (v <= 0.0f)
  {
    return 1.0f;
  }
  while (v > (10.0f * mag))
  {
    mag *= 10.0f;
  }
  while (v < mag)
  {
    mag /= 10.0f;
  }
  if (v <= mag)        { return mag; }
  if (v <= 2.0f * mag) { return 2.0f * mag; }
  if (v <= 2.5f * mag) { return 2.5f * mag; }
  if (v <= 3.0f * mag) { return 3.0f * mag; }
  if (v <= 4.0f * mag) { return 4.0f * mag; }
  if (v <= 5.0f * mag) { return 5.0f * mag; }
  if (v <= 6.0f * mag) { return 6.0f * mag; }
  if (v <= 8.0f * mag) { return 8.0f * mag; }
  return 10.0f * mag;
}

/* Axis limits that hold every point. The axis starts at 0 when zero is close
   to the data (most graphs); otherwise it zooms in on the data so that small
   changes still show, e.g. a stiff supply whose voltage only drops 0.15 V
   across the whole I-V sweep. Limits are multiples of a nice step, and the
   graph has two divisions (bottom, middle, top). */
static void nice_axis(float dmin, float dmax, float *lo, float *hi)
{
  float span;
  float step;

  /* A reading a hair below zero (sensor noise at 0 A) is still zero */
  if ((dmin < 0.0f) && (-dmin < (0.02f * (dmax - dmin))))
  {
    dmin = 0.0f;
  }
  if ((dmin >= 0.0f) && (dmin <= (dmax - dmin)))
  {
    *lo = 0.0f;
    *hi = nice_ceil(dmax);
    return;
  }
  span = dmax - dmin;
  if (span < (0.002f * fabsf(dmax)))
  {
    span = (dmax != 0.0f) ? (0.002f * fabsf(dmax)) : 1.0f;
  }
  step = nice_ceil(span / 2.0f);
  for (uint32_t tries = 0; tries < 8U; tries++)
  {
    *lo = floorf(dmin / step) * step;
    *hi = *lo + (2.0f * step);
    if (*hi >= dmax)
    {
      return;
    }
    step = nice_ceil(step * 1.01f);   /* next nice step up */
  }
}

static int16_t to_px(float v, float lo, float hi, int16_t p_lo, int16_t p_hi)
{
  float f = (hi > lo) ? ((v - lo) / (hi - lo)) : 0.0f;

  f = (f < 0.0f) ? 0.0f : ((f > 1.0f) ? 1.0f : f);
  return (int16_t)((float)p_lo + (f * (float)(p_hi - p_lo)) + 0.5f);
}

void UI_Graph(const SeqResult *r, uint16_t y_top, uint16_t y_bottom, bool alt)
{
  const int16_t x0 = 48;                            /* left edge of the plot area */
  const int16_t x1 = (int16_t)(UI_W - 10U);
  const int16_t y0 = (int16_t)(y_bottom - 16U);     /* x axis line */
  const int16_t y1 = (int16_t)(y_top + 4U);
  const float *ys;
  const char *y_label;
  float xmin, xmax, ymin, ymax;
  float xlo, xhi, ylo, yhi;
  char buf[16];
  int16_t px_prev = 0, py_prev = 0;

  if ((r == NULL) || (r->n == 0U))
  {
    UI_TextCentered((uint16_t)((y_top + y_bottom) / 2U), 2, "No data");
    return;
  }
  ys = alt ? r->y2 : r->y;
  y_label = alt ? r->y2_label : r->y_label;

  xmin = xmax = r->x[0];
  ymin = ymax = ys[0];
  for (uint16_t k = 1; k < r->n; k++)
  {
    if (r->x[k] > xmax) { xmax = r->x[k]; }
    if (r->x[k] < xmin) { xmin = r->x[k]; }
    if (ys[k] > ymax)   { ymax = ys[k]; }
    if (ys[k] < ymin)   { ymin = ys[k]; }
  }
  nice_axis(xmin, xmax, &xlo, &xhi);
  nice_axis(ymin, ymax, &ylo, &yhi);

  /* Axes, a tick and a dotted grid line at the middle and top */
  SharpLCD_DrawLine(x0, y0, x1, y0, UI_BLACK);
  SharpLCD_DrawLine(x0, y0, x0, y1, UI_BLACK);
  for (uint16_t t = 1; t <= 2U; t++)
  {
    int16_t xt = (int16_t)(x0 + ((x1 - x0) * (int16_t)t / 2));
    int16_t yt = (int16_t)(y0 - ((y0 - y1) * (int16_t)t / 2));
    SharpLCD_DrawLine(xt, y0, xt, (int16_t)(y0 + 3), UI_BLACK);
    SharpLCD_DrawLine((int16_t)(x0 - 3), yt, x0, yt, UI_BLACK);
    for (int16_t gx = x0; gx < x1; gx = (int16_t)(gx + 4))
    {
      SharpLCD_DrawPixel((uint16_t)gx, (uint16_t)yt, UI_BLACK);
    }
  }
  snprintf(buf, sizeof(buf), "%g", (double)yhi);
  UI_TextRight((uint16_t)(x0 - 4), (uint16_t)y1, 1, buf);
  snprintf(buf, sizeof(buf), "%g", (double)((ylo + yhi) / 2.0f));
  UI_TextRight((uint16_t)(x0 - 4), (uint16_t)((y0 + y1) / 2 - 3), 1, buf);
  snprintf(buf, sizeof(buf), "%g", (double)ylo);
  UI_TextRight((uint16_t)(x0 - 4), (uint16_t)(y0 - 7), 1, buf);
  snprintf(buf, sizeof(buf), "%g", (double)xlo);
  UI_Text((uint16_t)(x0 - 3), (uint16_t)(y0 + 5), 1, buf);
  snprintf(buf, sizeof(buf), "%g", (double)((xlo + xhi) / 2.0f));
  UI_Text((uint16_t)((x0 + x1) / 2 - 6), (uint16_t)(y0 + 5), 1, buf);
  snprintf(buf, sizeof(buf), "%g", (double)xhi);
  UI_TextRight((uint16_t)x1, (uint16_t)(y0 + 5), 1, buf);

  /* Least-squares fit (sweep: V = Voc - I x Rint; thermal: T = Tamb + R x P)
     as a dotted line under the data */
  if (!alt && (r->n >= 2U) && ((r->kind == SEQ_SWEEP) || (r->kind == SEQ_THERMAL)))
  {
    for (int16_t px = x0; px <= x1; px = (int16_t)(px + 3))
    {
      float xv = xlo + ((xhi - xlo) * (float)(px - x0) / (float)(x1 - x0));
      float yv = r->fit_a + (r->fit_b * xv);
      if ((yv >= ylo) && (yv <= yhi))
      {
        SharpLCD_DrawPixel((uint16_t)px, (uint16_t)to_px(yv, ylo, yhi, y0, y1), UI_BLACK);
      }
    }
  }

  /* The data: a small square at each point, joined by lines */
  for (uint16_t k = 0; k < r->n; k++)
  {
    int16_t px = to_px(r->x[k], xlo, xhi, x0, x1);
    int16_t py = to_px(ys[k], ylo, yhi, y0, y1);

    SharpLCD_FillRect((uint16_t)(px - 1), (uint16_t)(py - 1), 3, 3, UI_BLACK);
    if (k > 0U)
    {
      SharpLCD_DrawLine(px_prev, py_prev, px, py, UI_BLACK);
    }
    px_prev = px;
    py_prev = py;
  }

  /* Axis names last, on a white patch so lines never run through them */
  {
    uint16_t w = SharpLCD_TextWidth(y_label, 1);
    SharpLCD_FillRect((uint16_t)(x0 + 3), (uint16_t)(y1 + 2), (uint16_t)(w + 4U), 10, UI_WHITE);
    UI_Text((uint16_t)(x0 + 5), (uint16_t)(y1 + 3), 1, y_label);
    w = SharpLCD_TextWidth(r->x_label, 1);
    SharpLCD_FillRect((uint16_t)(x1 - w - 2), (uint16_t)(y0 - 12), (uint16_t)(w + 4U), 10, UI_WHITE);
    UI_TextRight((uint16_t)x1, (uint16_t)(y0 - 11), 1, r->x_label);
  }
}

void UI_Flush(void)
{
  (void)SharpLCD_Refresh();
}

/* ---- Parameter editor ------------------------------------------------------ */

static float get_value(const Param *p)
{
  switch (p->kind)
  {
    case PARAM_FLOAT:  return *(const float *)p->value;
    case PARAM_U16:    return (float)*(const uint16_t *)p->value;
    case PARAM_CHOICE: return (float)*(const uint8_t *)p->value;
    default:           return 0.0f;
  }
}

static void set_value(const Param *p, float v)
{
  if (v < p->min)
  {
    v = p->min;
  }
  if (v > p->max)
  {
    v = p->max;
  }
  switch (p->kind)
  {
    case PARAM_FLOAT:  *(float *)p->value = v;                        break;
    case PARAM_U16:    *(uint16_t *)p->value = (uint16_t)(v + 0.5f);  break;
    case PARAM_CHOICE: *(uint8_t *)p->value = (uint8_t)(v + 0.5f);    break;
    default:                                                          break;
  }
}

void ParamEditor_Init(ParamEditor *e, const Param *params, uint8_t count)
{
  e->params = params;
  e->count = count;
  e->sel = 0;
  e->top = 0;
  e->editing = false;
  e->step = 1.0f;
}

void ParamEditor_FormatValue(const Param *p, char *buf, uint32_t len)
{
  switch (p->kind)
  {
    case PARAM_FLOAT:
      snprintf(buf, len, "%.*f %s", p->decimals, (double)*(const float *)p->value, p->unit);
      break;
    case PARAM_U16:
      snprintf(buf, len, "%u %s", (unsigned)*(const uint16_t *)p->value, p->unit);
      break;
    case PARAM_CHOICE:
      snprintf(buf, len, "%s", p->choice(*(const uint8_t *)p->value));
      break;
    default:
      buf[0] = '\0';
      break;
  }
}

uint8_t ParamEditor_Handle(ParamEditor *e, const AnoEvents *ev, bool *changed)
{
  const Param *p = &e->params[e->sel];
  int32_t move = ev->wheel;

  if ((ev->pressed & ANO_BIT(ANO_UP)) != 0U)   { move--; }
  if ((ev->pressed & ANO_BIT(ANO_DOWN)) != 0U) { move++; }

  if (!e->editing)
  {
    if (move != 0)
    {
      UI_ListMove(&e->sel, &e->top, e->count, move);
    }
    if (ev->select_short || ((ev->pressed & ANO_BIT(ANO_RIGHT)) != 0U))
    {
      if (p->kind == PARAM_ACTION)
      {
        return p->action;
      }
      e->editing = true;
      e->step = (p->kind == PARAM_CHOICE) ? 1.0f : p->step;
    }
    else if (((ev->pressed & ANO_BIT(ANO_LEFT)) != 0U) || ev->select_long)
    {
      return PARAM_EXIT;
    }
    return PARAM_NO_ACTION;
  }

  /* Editing: the wheel changes the value, UP/DOWN make the step x10 / /10 */
  if (ev->wheel != 0)
  {
    float v = get_value(p);
    if (p->kind == PARAM_CHOICE)
    {
      int32_t n = (int32_t)(p->max + 1.0f);
      int32_t c = ((int32_t)v + ev->wheel) % n;
      v = (float)((c < 0) ? (c + n) : c);
    }
    else
    {
      v += (float)ev->wheel * e->step;
    }
    set_value(p, v);
    *changed = true;
  }
  if (p->kind != PARAM_CHOICE)
  {
    float biggest = (p->max - p->min);
    float smallest = (p->kind == PARAM_U16) ? 1.0f : p->step / 100.0f;
    if (((ev->pressed & ANO_BIT(ANO_UP)) != 0U) && ((e->step * 10.0f) <= biggest))
    {
      e->step *= 10.0f;
    }
    if (((ev->pressed & ANO_BIT(ANO_DOWN)) != 0U) && ((e->step / 10.0f) >= (smallest * 0.999f)))
    {
      e->step /= 10.0f;
    }
  }
  if (ev->select_short || ev->select_long || ((ev->pressed & ANO_BIT(ANO_LEFT)) != 0U))
  {
    e->editing = false;
  }
  return PARAM_NO_ACTION;
}

void ParamEditor_Draw(const ParamEditor *e)
{
  char val[24];

  for (uint16_t row = 0; (row < UI_ROWS) && ((e->top + row) < e->count); row++)
  {
    uint16_t idx = (uint16_t)(e->top + row);
    const Param *p = &e->params[idx];
    uint16_t y = (uint16_t)(UI_CONTENT_Y + (row * UI_ROW_H));
    bool selected = (idx == e->sel);

    if (selected && !e->editing)
    {
      SharpLCD_FillRect(0, y, UI_W, UI_ROW_H - 2U, UI_BLACK);
    }
    SharpLCD_DrawString(10, (uint16_t)(y + 7U), p->label, (selected && !e->editing) ? UI_WHITE : UI_BLACK, 2);

    if (p->kind == PARAM_ACTION)
    {
      continue;
    }
    ParamEditor_FormatValue(p, val, sizeof(val));
    {
      uint16_t w = SharpLCD_TextWidth(val, 2);
      uint16_t x = (uint16_t)(UI_W - w - 10U);
      if (selected && e->editing)
      {
        /* The value being edited is shown white-on-black in a box */
        SharpLCD_FillRect((uint16_t)(x - 4U), y, (uint16_t)(w + 8U), UI_ROW_H - 2U, UI_BLACK);
        SharpLCD_DrawString(x, (uint16_t)(y + 7U), val, UI_WHITE, 2);
      }
      else
      {
        SharpLCD_DrawString(x, (uint16_t)(y + 7U), val, selected ? UI_WHITE : UI_BLACK, 2);
      }
    }
  }
}
