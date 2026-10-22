/**
  ******************************************************************************
  * @file    ano_input.c
  * @brief   Adafruit ANO rotary navigation encoder input layer.
  ******************************************************************************
  */
#include "ano_input.h"
#include "seesaw.h"

/* seesaw GPIO pin wired to each button on the ANO board */
static const uint8_t button_pin[ANO_BUTTON_COUNT] =
{
  [ANO_SELECT] = 1,
  [ANO_UP]     = 2,
  [ANO_LEFT]   = 3,
  [ANO_DOWN]   = 4,
  [ANO_RIGHT]  = 5,
};

#define ANO_LONG_PRESS_MS     1000U
#define ANO_REPEAT_DELAY_MS   400U    /* hold this long before auto-repeat starts */
#define ANO_REPEAT_RATE_MS    100U
#define ANO_MIN_POLL_MS       10U     /* never hammer the bus faster than this */
#define ANO_HELD_POLL_MS      20U     /* while a button is down (timing needs it) */
#define ANO_IDLE_POLL_MS      200U    /* fallback in case INT is not connected */

static Seesaw ss;
static uint32_t button_mask;            /* seesaw pin mask of all 5 buttons */
static volatile uint8_t irq_pending;
static volatile uint32_t irq_count;

static int32_t position;
static uint32_t last_raw_position;
static uint8_t prev_held;
static uint32_t last_poll_ms;
static uint32_t next_repeat_ms[ANO_BUTTON_COUNT];
static uint32_t select_down_ms;
static bool select_long_fired;

bool ANO_IntPinLow(void)
{
  return HAL_GPIO_ReadPin(ENC_INT_GPIO_Port, ENC_INT_Pin) == GPIO_PIN_RESET;
}

HAL_StatusTypeDef ANO_Init(I2C_HandleTypeDef *hi2c)
{
  uint32_t discard;

  if (Seesaw_Begin(&ss, hi2c, ANO_I2C_ADDR) != HAL_OK)
  {
    return HAL_ERROR;
  }

  button_mask = 0;
  for (uint32_t b = 0; b < ANO_BUTTON_COUNT; b++)
  {
    button_mask |= (1UL << button_pin[b]);
  }

  /* Buttons short to ground when pressed, so: inputs with pull-ups on.
     Writing 1s to BULK_SET selects pull-UP (rather than pull-down). */
  if ((Seesaw_Write32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_DIRCLR_BULK, button_mask) != HAL_OK) ||
      (Seesaw_Write32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_PULLENSET, button_mask) != HAL_OK) ||
      (Seesaw_Write32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_BULK_SET, button_mask) != HAL_OK))
  {
    return HAL_ERROR;
  }

  /* Pull INT low on any button change or wheel movement */
  uint8_t enable = 0x01;
  if ((Seesaw_Write32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_INTENSET, button_mask) != HAL_OK) ||
      (Seesaw_Write(&ss, SEESAW_ENCODER_BASE, SEESAW_ENCODER_INTENSET, &enable, 1) != HAL_OK))
  {
    return HAL_ERROR;
  }

  /* Remember where the wheel is now; movement is measured from here */
  if (Seesaw_Read32(&ss, SEESAW_ENCODER_BASE, SEESAW_ENCODER_POSITION, &last_raw_position) != HAL_OK)
  {
    return HAL_ERROR;
  }
  (void)Seesaw_Read32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_INTFLAG, &discard);

  position = 0;
  prev_held = 0;
  select_long_fired = false;
  irq_pending = 0;
  last_poll_ms = HAL_GetTick();
  return HAL_OK;
}

void ANO_IrqNotify(void)
{
  irq_pending = 1;
  irq_count++;
}

bool ANO_PollDue(void)
{
  uint32_t since = HAL_GetTick() - last_poll_ms;

  if (since < ANO_MIN_POLL_MS)
  {
    return false;
  }
  if ((irq_pending != 0U) || ANO_IntPinLow())
  {
    return true;
  }
  if (prev_held != 0U)
  {
    return since >= ANO_HELD_POLL_MS;
  }
  return since >= ANO_IDLE_POLL_MS;
}

HAL_StatusTypeDef ANO_Poll(AnoEvents *ev)
{
  uint32_t now = HAL_GetTick();
  uint32_t pins;
  uint32_t raw_position;
  int32_t delta;
  uint8_t held = 0;

  last_poll_ms = now;
  irq_pending = 0;   /* cleared before reading so an edge during the read is kept */

  if ((Seesaw_Read32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_BULK, &pins) != HAL_OK) ||
      (Seesaw_Read32(&ss, SEESAW_ENCODER_BASE, SEESAW_ENCODER_POSITION, &raw_position) != HAL_OK))
  {
    return HAL_ERROR;
  }

  /* Still asserted after reading the encoder means a button interrupt is
     pending; reading INTFLAG releases the INT line */
  if (ANO_IntPinLow())
  {
    uint32_t flags;
    (void)Seesaw_Read32(&ss, SEESAW_GPIO_BASE, SEESAW_GPIO_INTFLAG, &flags);
  }

  for (uint32_t b = 0; b < ANO_BUTTON_COUNT; b++)
  {
    if ((pins & (1UL << button_pin[b])) == 0U)   /* active-low: 0 = pressed */
    {
      held |= ANO_BIT(b);
    }
  }

  /* Unsigned subtraction then cast handles the counter wrapping around */
  delta = (int32_t)(raw_position - last_raw_position);
  last_raw_position = raw_position;
#if ANO_WHEEL_INVERT
  delta = -delta;
#endif
  position += delta;

  ev->wheel = delta;
  ev->held = held;
  ev->pressed = 0;
  ev->select_short = false;
  ev->select_long = false;
  ev->changed = (delta != 0) || (held != prev_held);

  /* D-pad: event on press, then auto-repeat while held */
  for (uint32_t b = ANO_UP; b < ANO_BUTTON_COUNT; b++)
  {
    uint8_t bit = ANO_BIT(b);

    if (((held & bit) != 0U) && ((prev_held & bit) == 0U))
    {
      ev->pressed |= bit;
      next_repeat_ms[b] = now + ANO_REPEAT_DELAY_MS;
    }
    else if (((held & bit) != 0U) && ((int32_t)(now - next_repeat_ms[b]) >= 0))
    {
      ev->pressed |= bit;
      next_repeat_ms[b] = now + ANO_REPEAT_RATE_MS;
    }
  }

  /* SELECT: short press fires on release, long press fires while held */
  if (((held & ANO_BIT(ANO_SELECT)) != 0U) && ((prev_held & ANO_BIT(ANO_SELECT)) == 0U))
  {
    select_down_ms = now;
    select_long_fired = false;
  }
  if (((held & ANO_BIT(ANO_SELECT)) != 0U) && !select_long_fired &&
      ((now - select_down_ms) >= ANO_LONG_PRESS_MS))
  {
    ev->select_long = true;
    select_long_fired = true;
  }
  if (((held & ANO_BIT(ANO_SELECT)) == 0U) && ((prev_held & ANO_BIT(ANO_SELECT)) != 0U) &&
      !select_long_fired)
  {
    ev->select_short = true;
  }

  if ((ev->pressed != 0U) || ev->select_short || ev->select_long)
  {
    ev->changed = true;
  }
  prev_held = held;
  return HAL_OK;
}

int32_t ANO_GetPosition(void)
{
  return position;
}

uint32_t ANO_GetIrqCount(void)
{
  return irq_count;
}

uint8_t ANO_GetHwId(void)
{
  return ss.hw_id;
}

uint32_t ANO_GetVersion(void)
{
  return ss.version;
}
