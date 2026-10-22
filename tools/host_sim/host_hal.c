/**
  ******************************************************************************
  * @file    host_hal.c
  * @brief   Fake STM32 HAL for running the e-load firmware on a PC.
  *
  *  - Time: HAL_GetTick() returns simulated milliseconds (host_ms).
  *  - ADC:  host_adc_tick() plays the part of TIM6 + ADC + DMA, filling the
  *          VREFINT / temperature ranks and calling HAL_ADC_ConvCpltCallback,
  *          which runs the real Control_Tick() (the simulated load supplies
  *          the VMON / IMON / NTC readings, exactly as on the Nucleo).
  *  - SPI:  a model of the Sharp LS027B7DH01 decodes the bytes the real
  *          display driver sends (command, line address, 50 data bytes,
  *          trailer) into a panel image, and checks VCOM keeps alternating.
  *  - Flash: one 2 KB page in PC memory stands in for the settings page.
  *  - UART: host_console_send() feeds characters to the console's receive
  *          interrupt handler.
  ******************************************************************************
  */
#include "main.h"
#include "host_sim.h"
#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* ---- Handles that CubeMX's main.c would normally create --------------------- */
SPI_HandleTypeDef hspi1;
I2C_HandleTypeDef hi2c1;
IWDG_HandleTypeDef hiwdg;
ADC_HandleTypeDef hadc1 = { ADC1 };
DMA_HandleTypeDef hdma_adc1;
static DAC_TypeDef host_dac;
DAC_HandleTypeDef hdac1 = { &host_dac };
TIM_HandleTypeDef htim3 = { 6799U, { 0U, 0U, 0U, 0U } };   /* 25 kHz PWM at 170 MHz */
TIM_HandleTypeDef htim6;
static USART_TypeDef host_usart;
UART_HandleTypeDef hcom_uart[1] = { { &host_usart } };

GPIO_TypeDef host_gpioa = { 0 }, host_gpiob = { 1 }, host_gpioc = { 2 };
ADC_TypeDef host_adc1;
uint32_t SystemCoreClock = 170000000U;

/* Typical factory values for an STM32G474 (measured at VDDA = 3.0 V) */
uint16_t host_vrefint_cal = 1654U;
uint16_t host_ts_cal1 = 1037U;
uint16_t host_ts_cal2 = 1379U;

/* Linker symbols used by settings.c to check the program fits below the
   settings page */
uint32_t _sdata = 1U;
uint32_t _edata = 2U;
uint32_t _sidata = 3U;

uint32_t host_ms;
HostStats host_stats;
bool host_toggle_on = true;
bool host_load_en;

/* ---- Time --------------------------------------------------------------------- */
uint32_t HAL_GetTick(void)
{
  return host_ms;
}

/* ---- Errors and resets ---------------------------------------------------------- */
void Error_Handler(void)
{
  printf("HOST: Error_Handler() called at %lu ms\n", (unsigned long)host_ms);
  exit(2);
}

void NVIC_SystemReset(void)
{
  printf("HOST: NVIC_SystemReset() requested at %lu ms\n", (unsigned long)host_ms);
  host_stats.resets++;
}

HAL_StatusTypeDef HAL_IWDG_Refresh(IWDG_HandleTypeDef *h)
{
  (void)h;
  host_stats.wdg_refreshes++;
  return HAL_OK;
}

void HAL_NVIC_SetPriority(int irq, uint32_t pre, uint32_t sub) { (void)irq; (void)pre; (void)sub; }
void HAL_NVIC_EnableIRQ(int irq) { (void)irq; }

/* ---- Sharp memory LCD model ------------------------------------------------------ */
#define PANEL_W_BYTES 50U
#define PANEL_H       240U

static uint8_t panel[PANEL_H][PANEL_W_BYTES];   /* bit = 1 is white, bit 0 = leftmost */
static bool cs_high;
static enum { P_CMD, P_ADDR, P_DATA, P_DUMMY, P_END } pstate;
static uint32_t pline, pbyte;
static int last_vcom = -1;
static uint32_t last_vcom_ms;

static void panel_command(uint8_t cmd)
{
  int vcom = (cmd & 0x02U) ? 1 : 0;

  if ((last_vcom >= 0) && (vcom != last_vcom))
  {
    uint32_t gap = host_ms - last_vcom_ms;
    if (gap > host_stats.vcom_max_gap_ms)
    {
      host_stats.vcom_max_gap_ms = gap;
    }
    last_vcom_ms = host_ms;
    host_stats.vcom_toggles++;
  }
  else if (last_vcom < 0)
  {
    last_vcom_ms = host_ms;
  }
  last_vcom = vcom;

  if (cmd & 0x04U)
  {
    memset(panel, 0xFF, sizeof(panel));
    host_stats.panel_clears++;
  }
  pstate = (cmd & 0x01U) ? P_ADDR : P_END;
}

void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state)
{
  if ((port == LCD_CS_GPIO_Port) && (pin == LCD_CS_Pin))
  {
    if ((state == GPIO_PIN_SET) && !cs_high)
    {
      pstate = P_CMD;
    }
    else if ((state == GPIO_PIN_RESET) && cs_high && (pstate == P_DATA))
    {
      host_stats.panel_errors++;      /* chip select dropped in the middle of a line */
    }
    cs_high = (state == GPIO_PIN_SET);
  }
  else if ((port == LOAD_EN_GPIO_Port) && (pin == LOAD_EN_Pin))
  {
    host_load_en = (state == GPIO_PIN_SET);
  }
}

GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin)
{
  if ((port == PWR_SW_GPIO_Port) && (pin == PWR_SW_Pin))
  {
    return host_toggle_on ? GPIO_PIN_RESET : GPIO_PIN_SET;   /* closed to GND = ON */
  }
  return GPIO_PIN_SET;
}

HAL_StatusTypeDef HAL_SPI_Transmit(SPI_HandleTypeDef *h, uint8_t *data, uint16_t len, uint32_t timeout)
{
  (void)h;
  (void)timeout;
  host_stats.spi_bytes += len;
  for (uint16_t k = 0; k < len; k++)
  {
    uint8_t b = data[k];
    if (!cs_high)
    {
      host_stats.panel_errors++;      /* data sent with the panel deselected */
      continue;
    }
    switch (pstate)
    {
      case P_CMD:
        panel_command(b);
        break;
      case P_ADDR:
        if (b == 0U)
        {
          pstate = P_END;             /* trailer */
        }
        else if (b > PANEL_H)
        {
          host_stats.panel_errors++;
          pstate = P_END;
        }
        else
        {
          pline = (uint32_t)b - 1U;
          pbyte = 0;
          pstate = P_DATA;
        }
        break;
      case P_DATA:
        panel[pline][pbyte++] = b;
        if (pbyte >= PANEL_W_BYTES)
        {
          host_stats.panel_lines++;
          pstate = P_DUMMY;
        }
        break;
      case P_DUMMY:
        pstate = P_ADDR;
        break;
      default:
        break;
    }
  }
  return HAL_OK;
}

bool host_panel_pixel_white(uint32_t x, uint32_t y)
{
  return (panel[y][x / 8U] >> (x % 8U)) & 1U;
}

bool host_panel_save_pgm(const char *path)
{
  FILE *f = fopen(path, "wb");
  if (f == NULL)
  {
    return false;
  }
  fprintf(f, "P5\n400 240\n255\n");
  for (uint32_t y = 0; y < PANEL_H; y++)
  {
    for (uint32_t x = 0; x < 400U; x++)
    {
      fputc(host_panel_pixel_white(x, y) ? 255 : 0, f);
    }
  }
  fclose(f);
  return true;
}

/* ---- DAC / timers --------------------------------------------------------------- */
HAL_StatusTypeDef HAL_DAC_Start(DAC_HandleTypeDef *h, uint32_t ch) { (void)h; (void)ch; return HAL_OK; }

HAL_StatusTypeDef HAL_DAC_SetValue(DAC_HandleTypeDef *h, uint32_t ch, uint32_t align, uint32_t value)
{
  (void)ch;
  (void)align;
  h->Instance->DHR12R1 = value;
  return HAL_OK;
}

uint32_t host_dac_code(void)
{
  return host_dac.DHR12R1;
}

HAL_StatusTypeDef HAL_TIM_PWM_Start(TIM_HandleTypeDef *h, uint32_t ch) { (void)h; (void)ch; return HAL_OK; }
HAL_StatusTypeDef HAL_TIM_Base_Start(TIM_HandleTypeDef *h) { (void)h; return HAL_OK; }

/* ---- ADC + DMA ------------------------------------------------------------------- */
static uint16_t *adc_dma_buf;
static uint32_t adc_dma_len;

HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef *h, uint32_t mode) { (void)h; (void)mode; return HAL_OK; }

HAL_StatusTypeDef HAL_ADC_Start_DMA(ADC_HandleTypeDef *h, uint32_t *buf, uint32_t len)
{
  (void)h;
  adc_dma_buf = (uint16_t *)buf;
  adc_dma_len = len;
  return HAL_OK;
}

/* One TIM6 trigger: the 9 conversions finish and DMA raises "complete".
   Ranks 0-4, 7, 8 (VMON, IMON1-3, NTC1-3) are replaced by the simulated load inside
   Board_ReadAnalog, so only VREFINT (rank 5) and the temperature sensor
   (rank 6) need believable values: VDDA = 3.30 V and a 35 C die. */
void host_adc_tick(void)
{
  if ((adc_dma_buf != NULL) && (adc_dma_len >= 7U))
  {
    adc_dma_buf[5] = (uint16_t)(16.0 * (1.212 / 3.30) * 4095.0);
    adc_dma_buf[6] = (uint16_t)(16.0 * (0.7725 / 3.30) * 4095.0);
  }
  host_stats.adc_ticks++;
  HAL_ADC_ConvCpltCallback(&hadc1);
}

/* ---- Flash: one 2 KB page in PC memory -------------------------------------------- */
FLASH_TypeDef host_flash_regs = { FLASH_OPTR_DBANK };   /* dual bank, 2 KB pages */
uint32_t host_flash_base;
static uint8_t *flash_page;

void host_flash_init(void)
{
  /* High address so it sits "above" the program image, like the real last page */
  flash_page = (uint8_t *)VirtualAlloc((void *)0x50000000, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  if (flash_page == NULL)
  {
    flash_page = (uint8_t *)VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  }
  memset(flash_page, 0xFF, 2048);
  host_flash_base = (uint32_t)(uintptr_t)flash_page + 2048U - (512U * 1024U);
}

HAL_StatusTypeDef HAL_FLASH_Unlock(void) { return HAL_OK; }
HAL_StatusTypeDef HAL_FLASH_Lock(void) { return HAL_OK; }

HAL_StatusTypeDef HAL_FLASHEx_Erase(FLASH_EraseInitTypeDef *e, uint32_t *page_error)
{
  *page_error = 0xFFFFFFFFU;
  if ((e->Banks != FLASH_BANK_2) || (e->Page != 127U) || (e->NbPages != 1U))
  {
    host_stats.flash_errors++;
    return HAL_ERROR;
  }
  memset(flash_page, 0xFF, 2048);
  host_stats.flash_erases++;
  return HAL_OK;
}

HAL_StatusTypeDef HAL_FLASH_Program(uint32_t type, uint32_t addr, uint64_t data)
{
  uint32_t base = (uint32_t)(uintptr_t)flash_page;
  (void)type;
  if ((addr < base) || ((addr + 8U) > (base + 2048U)) || ((addr % 8U) != 0U))
  {
    host_stats.flash_errors++;
    return HAL_ERROR;
  }
  memcpy((void *)(uintptr_t)addr, &data, 8);
  return HAL_OK;
}

/* ---- Serial port ------------------------------------------------------------------- */
static int rx_pending;

int host_uart_flag(uint32_t flag)
{
  if (flag == UART_FLAG_RXNE)
  {
    int r = rx_pending;
    rx_pending = 0;          /* reading RDR clears RXNE on the real chip */
    return r;
  }
  return 0;
}

void host_console_send(const char *line)
{
  extern void Console_UartIrq(void);

  for (const char *c = line; ; c++)
  {
    host_usart.RDR = (*c != '\0') ? (uint8_t)*c : (uint8_t)'\r';
    rx_pending = 1;
    Console_UartIrq();
    if (*c == '\0')
    {
      break;
    }
  }
}
