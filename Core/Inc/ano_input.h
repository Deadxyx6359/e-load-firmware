/**
  ******************************************************************************
  * @file    ano_input.h
  * @brief   Adafruit ANO rotary navigation encoder (product 5740) input layer.
  *          Turns raw seesaw readings into UI events: wheel steps, button
  *          presses with auto-repeat, and short/long presses of SELECT.
  ******************************************************************************
  */
#ifndef ANO_INPUT_H
#define ANO_INPUT_H

#include "main.h"
#include <stdbool.h>

#define ANO_I2C_ADDR        0x49U    /* default; A0-A3 jumpers add 1/2/4/8 */
#define ANO_PRODUCT_ID      5740U

/* Set to 1 if turning the wheel clockwise scrolls the wrong way */
#define ANO_WHEEL_INVERT    0

typedef enum
{
  ANO_SELECT = 0,   /* centre button */
  ANO_UP,
  ANO_LEFT,
  ANO_DOWN,
  ANO_RIGHT,
  ANO_BUTTON_COUNT
} AnoButton;

#define ANO_BIT(b)  ((uint8_t)(1U << (b)))

typedef struct
{
  int32_t wheel;        /* detents turned since the last poll (+ = clockwise) */
  uint8_t held;         /* ANO_BIT(b) set while button b is down */
  uint8_t pressed;      /* ANO_BIT(b) for d-pad presses, including auto-repeats */
  bool select_short;    /* SELECT released before the long-press time */
  bool select_long;     /* SELECT held for ANO_LONG_PRESS_MS (fires once) */
  bool changed;         /* anything at all changed since the last poll */
} AnoEvents;

/* Finds the board, enables button pull-ups and turns on the INT output */
HAL_StatusTypeDef ANO_Init(I2C_HandleTypeDef *hi2c);

/* True when it is worth talking to the board: INT fired, a button is held
   (for auto-repeat / long-press timing), or a slow fallback poll is due */
bool ANO_PollDue(void);

/* Reads the board and fills in events */
HAL_StatusTypeDef ANO_Poll(AnoEvents *ev);

/* Call from HAL_GPIO_EXTI_Callback when the INT pin falls */
void ANO_IrqNotify(void);

/* Diagnostics for the Live Inputs / About screens */
int32_t  ANO_GetPosition(void);
uint32_t ANO_GetIrqCount(void);
uint8_t  ANO_GetHwId(void);
uint32_t ANO_GetVersion(void);
bool     ANO_IntPinLow(void);

#endif /* ANO_INPUT_H */
