#include "sharp_lcd.h"
#include <string.h>

#define CMD_WRITE_LINE   0x01U
#define CMD_VCOM         0x02U
#define CMD_CLEAR        0x04U

#define BYTES_PER_LINE   (SHARP_LCD_WIDTH / 8U)
#define SPI_TIMEOUT_MS   100U

#define FONT_WIDTH       5U
#define FONT_HEIGHT      7U
#define FONT_FIRST_CHAR  0x20U
#define FONT_LAST_CHAR   0x7EU

static SPI_HandleTypeDef *lcd_spi;
static uint8_t vcom_bit = CMD_VCOM;
static uint8_t framebuffer[SHARP_LCD_HEIGHT * BYTES_PER_LINE];
static uint8_t invert_mask = 0x00;

/* What the panel is currently showing, so Refresh() only sends lines that
   changed. A full screen takes ~75 ms at 1.33 MHz; a few changed numbers
   take a few ms. */
static uint8_t shown[SHARP_LCD_HEIGHT * BYTES_PER_LINE];
static uint8_t shown_valid;

static const uint8_t font5x7[][FONT_WIDTH] =
{
  {0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
  {0x00, 0x00, 0x5F, 0x00, 0x00}, /* !   */
  {0x00, 0x07, 0x00, 0x07, 0x00}, /* "   */
  {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* #   */
  {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* $   */
  {0x23, 0x13, 0x08, 0x64, 0x62}, /* %   */
  {0x36, 0x49, 0x55, 0x22, 0x50}, /* &   */
  {0x00, 0x05, 0x03, 0x00, 0x00}, /* '   */
  {0x00, 0x1C, 0x22, 0x41, 0x00}, /* (   */
  {0x00, 0x41, 0x22, 0x1C, 0x00}, /* )   */
  {0x14, 0x08, 0x3E, 0x08, 0x14}, /* *   */
  {0x08, 0x08, 0x3E, 0x08, 0x08}, /* +   */
  {0x00, 0x50, 0x30, 0x00, 0x00}, /* ,   */
  {0x08, 0x08, 0x08, 0x08, 0x08}, /* -   */
  {0x00, 0x60, 0x60, 0x00, 0x00}, /* .   */
  {0x20, 0x10, 0x08, 0x04, 0x02}, /* /   */
  {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* 0   */
  {0x00, 0x42, 0x7F, 0x40, 0x00}, /* 1   */
  {0x42, 0x61, 0x51, 0x49, 0x46}, /* 2   */
  {0x21, 0x41, 0x45, 0x4B, 0x31}, /* 3   */
  {0x18, 0x14, 0x12, 0x7F, 0x10}, /* 4   */
  {0x27, 0x45, 0x45, 0x45, 0x39}, /* 5   */
  {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* 6   */
  {0x01, 0x71, 0x09, 0x05, 0x03}, /* 7   */
  {0x36, 0x49, 0x49, 0x49, 0x36}, /* 8   */
  {0x06, 0x49, 0x49, 0x29, 0x1E}, /* 9   */
  {0x00, 0x36, 0x36, 0x00, 0x00}, /* :   */
  {0x00, 0x56, 0x36, 0x00, 0x00}, /* ;   */
  {0x08, 0x14, 0x22, 0x41, 0x00}, /* <   */
  {0x14, 0x14, 0x14, 0x14, 0x14}, /* =   */
  {0x00, 0x41, 0x22, 0x14, 0x08}, /* >   */
  {0x02, 0x01, 0x51, 0x09, 0x06}, /* ?   */
  {0x32, 0x49, 0x79, 0x41, 0x3E}, /* @   */
  {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* A   */
  {0x7F, 0x49, 0x49, 0x49, 0x36}, /* B   */
  {0x3E, 0x41, 0x41, 0x41, 0x22}, /* C   */
  {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* D   */
  {0x7F, 0x49, 0x49, 0x49, 0x41}, /* E   */
  {0x7F, 0x09, 0x09, 0x09, 0x01}, /* F   */
  {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* G   */
  {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* H   */
  {0x00, 0x41, 0x7F, 0x41, 0x00}, /* I   */
  {0x20, 0x40, 0x41, 0x3F, 0x01}, /* J   */
  {0x7F, 0x08, 0x14, 0x22, 0x41}, /* K   */
  {0x7F, 0x40, 0x40, 0x40, 0x40}, /* L   */
  {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* M   */
  {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* N   */
  {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* O   */
  {0x7F, 0x09, 0x09, 0x09, 0x06}, /* P   */
  {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* Q   */
  {0x7F, 0x09, 0x19, 0x29, 0x46}, /* R   */
  {0x46, 0x49, 0x49, 0x49, 0x31}, /* S   */
  {0x01, 0x01, 0x7F, 0x01, 0x01}, /* T   */
  {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* U   */
  {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* V   */
  {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* W   */
  {0x63, 0x14, 0x08, 0x14, 0x63}, /* X   */
  {0x07, 0x08, 0x70, 0x08, 0x07}, /* Y   */
  {0x61, 0x51, 0x49, 0x45, 0x43}, /* Z   */
  {0x00, 0x7F, 0x41, 0x41, 0x00}, /* [   */
  {0x02, 0x04, 0x08, 0x10, 0x20}, /* \   */
  {0x00, 0x41, 0x41, 0x7F, 0x00}, /* ]   */
  {0x04, 0x02, 0x01, 0x02, 0x04}, /* ^   */
  {0x40, 0x40, 0x40, 0x40, 0x40}, /* _   */
  {0x00, 0x01, 0x02, 0x04, 0x00}, /* `   */
  {0x20, 0x54, 0x54, 0x54, 0x78}, /* a   */
  {0x7F, 0x48, 0x44, 0x44, 0x38}, /* b   */
  {0x38, 0x44, 0x44, 0x44, 0x20}, /* c   */
  {0x38, 0x44, 0x44, 0x48, 0x7F}, /* d   */
  {0x38, 0x54, 0x54, 0x54, 0x18}, /* e   */
  {0x08, 0x7E, 0x09, 0x01, 0x02}, /* f   */
  {0x0C, 0x52, 0x52, 0x52, 0x3E}, /* g   */
  {0x7F, 0x08, 0x04, 0x04, 0x78}, /* h   */
  {0x00, 0x44, 0x7D, 0x40, 0x00}, /* i   */
  {0x20, 0x40, 0x44, 0x3D, 0x00}, /* j   */
  {0x7F, 0x10, 0x28, 0x44, 0x00}, /* k   */
  {0x00, 0x41, 0x7F, 0x40, 0x00}, /* l   */
  {0x7C, 0x04, 0x18, 0x04, 0x78}, /* m   */
  {0x7C, 0x08, 0x04, 0x04, 0x78}, /* n   */
  {0x38, 0x44, 0x44, 0x44, 0x38}, /* o   */
  {0x7C, 0x14, 0x14, 0x14, 0x08}, /* p   */
  {0x08, 0x14, 0x14, 0x18, 0x7C}, /* q   */
  {0x7C, 0x08, 0x04, 0x04, 0x08}, /* r   */
  {0x48, 0x54, 0x54, 0x54, 0x20}, /* s   */
  {0x04, 0x3F, 0x44, 0x40, 0x20}, /* t   */
  {0x3C, 0x40, 0x40, 0x20, 0x7C}, /* u   */
  {0x1C, 0x20, 0x40, 0x20, 0x1C}, /* v   */
  {0x3C, 0x40, 0x30, 0x40, 0x3C}, /* w   */
  {0x44, 0x28, 0x10, 0x28, 0x44}, /* x   */
  {0x0C, 0x50, 0x50, 0x50, 0x3C}, /* y   */
  {0x44, 0x64, 0x54, 0x4C, 0x44}, /* z   */
  {0x00, 0x08, 0x36, 0x41, 0x00}, /* {   */
  {0x00, 0x00, 0x7F, 0x00, 0x00}, /* |   */
  {0x00, 0x41, 0x36, 0x08, 0x00}, /* }   */
  {0x08, 0x04, 0x08, 0x10, 0x08}, /* ~   */
};

static void delay_us(uint32_t us)
{
  volatile uint32_t n = (SystemCoreClock / 4000000U) * us;
  while (n-- != 0U)
  {
  }
}

static void cs_high(void)
{
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);
  delay_us(10);
}

static void cs_low(void)
{
  delay_us(10);
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_RESET);
}

static void spi_send(const uint8_t *data, uint16_t len)
{
  if (HAL_SPI_Transmit(lcd_spi, (uint8_t *)data, len, SPI_TIMEOUT_MS) != HAL_OK)
  {
    Error_Handler();
  }
}

static uint8_t next_command(uint8_t cmd)
{
  uint8_t out = cmd | vcom_bit;
  vcom_bit ^= CMD_VCOM;
  return out;
}

void SharpLCD_Init(SPI_HandleTypeDef *hspi)
{
  lcd_spi = hspi;
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_RESET);
  SharpLCD_Fill(SHARP_LCD_WHITE);
  SharpLCD_ClearDisplay();
}

void SharpLCD_Fill(uint8_t color)
{
  memset(framebuffer, (color == SHARP_LCD_WHITE) ? 0xFF : 0x00, sizeof(framebuffer));
}

void SharpLCD_DrawPixel(uint16_t x, uint16_t y, uint8_t color)
{
  uint32_t idx;
  uint8_t mask;

  if ((x >= SHARP_LCD_WIDTH) || (y >= SHARP_LCD_HEIGHT))
  {
    return;
  }

  idx = ((uint32_t)y * BYTES_PER_LINE) + (x / 8U);
  mask = (uint8_t)(1U << (x % 8U));
  if (color == SHARP_LCD_WHITE)
  {
    framebuffer[idx] |= mask;
  }
  else
  {
    framebuffer[idx] &= (uint8_t)~mask;
  }
}

void SharpLCD_DrawChar(uint16_t x, uint16_t y, char c, uint8_t color, uint8_t scale)
{
  const uint8_t *glyph;

  if (((uint8_t)c < FONT_FIRST_CHAR) || ((uint8_t)c > FONT_LAST_CHAR))
  {
    c = '?';
  }
  glyph = font5x7[(uint8_t)c - FONT_FIRST_CHAR];

  for (uint16_t col = 0; col < FONT_WIDTH; col++)
  {
    for (uint16_t row = 0; row < FONT_HEIGHT; row++)
    {
      if ((glyph[col] & (1U << row)) == 0U)
      {
        continue;
      }
      for (uint16_t dx = 0; dx < scale; dx++)
      {
        for (uint16_t dy = 0; dy < scale; dy++)
        {
          SharpLCD_DrawPixel(x + (col * scale) + dx, y + (row * scale) + dy, color);
        }
      }
    }
  }
}

void SharpLCD_DrawString(uint16_t x, uint16_t y, const char *s, uint8_t color, uint8_t scale)
{
  uint16_t advance = (FONT_WIDTH + 1U) * scale;

  while (*s != '\0')
  {
    SharpLCD_DrawChar(x, y, *s, color, scale);
    x += advance;
    s++;
  }
}

uint16_t SharpLCD_Refresh(void)
{
  uint8_t line[BYTES_PER_LINE + 2U];
  uint8_t cmd;
  uint8_t trailer = 0x00;
  uint16_t sent = 0;

  for (uint16_t y = 0; y < SHARP_LCD_HEIGHT; y++)
  {
    uint8_t *was = &shown[(uint32_t)y * BYTES_PER_LINE];

    for (uint16_t i = 0; i < BYTES_PER_LINE; i++)
    {
      line[1U + i] = framebuffer[((uint32_t)y * BYTES_PER_LINE) + i] ^ invert_mask;
    }
    if ((shown_valid != 0U) && (memcmp(&line[1], was, BYTES_PER_LINE) == 0))
    {
      continue;
    }

    /* Lines don't have to be consecutive: each carries its own address */
    if (sent == 0U)
    {
      cmd = next_command(CMD_WRITE_LINE);
      cs_high();
      spi_send(&cmd, 1);
    }
    line[0] = (uint8_t)(y + 1U);
    line[BYTES_PER_LINE + 1U] = 0x00;
    spi_send(line, sizeof(line));
    memcpy(was, &line[1], BYTES_PER_LINE);
    sent++;
  }

  if (sent != 0U)
  {
    spi_send(&trailer, 1);
    cs_low();
  }
  else
  {
    SharpLCD_ToggleVcom();   /* nothing changed: still keep VCOM alternating */
  }
  shown_valid = 1U;
  return sent;
}

void SharpLCD_ForceFullRefresh(void)
{
  shown_valid = 0U;
}

void SharpLCD_ClearDisplay(void)
{
  uint8_t buf[2] = { next_command(CMD_CLEAR), 0x00 };

  cs_high();
  spi_send(buf, sizeof(buf));
  cs_low();
  memset(shown, 0xFF, sizeof(shown));   /* panel is now all white (1 = white) */
  shown_valid = 1U;
}

void SharpLCD_ToggleVcom(void)
{
  uint8_t buf[2] = { next_command(0x00), 0x00 };

  cs_high();
  spi_send(buf, sizeof(buf));
  cs_low();
}

void SharpLCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t color)
{
  for (uint16_t row = y; row < (uint16_t)(y + h); row++)
  {
    for (uint16_t col = x; col < (uint16_t)(x + w); col++)
    {
      SharpLCD_DrawPixel(col, row, color);
    }
  }
}

void SharpLCD_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t color)
{
  SharpLCD_FillRect(x, y, w, 1, color);
  SharpLCD_FillRect(x, (uint16_t)(y + h - 1U), w, 1, color);
  SharpLCD_FillRect(x, y, 1, h, color);
  SharpLCD_FillRect((uint16_t)(x + w - 1U), y, 1, h, color);
}

void SharpLCD_InvertPixel(uint16_t x, uint16_t y)
{
  if ((x >= SHARP_LCD_WIDTH) || (y >= SHARP_LCD_HEIGHT))
  {
    return;
  }
  framebuffer[((uint32_t)y * BYTES_PER_LINE) + (x / 8U)] ^= (uint8_t)(1U << (x % 8U));
}

uint16_t SharpLCD_TextWidth(const char *s, uint8_t scale)
{
  uint16_t len = (uint16_t)strlen(s);

  /* 6 px per glyph including the gap, minus the gap after the last one */
  return (len == 0U) ? 0U : (uint16_t)(((len * (FONT_WIDTH + 1U)) - 1U) * scale);
}

void SharpLCD_SetInverted(uint8_t inverted)
{
  invert_mask = (inverted != 0U) ? 0xFFU : 0x00U;
}

void SharpLCD_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color)
{
  /* Bresenham's line algorithm: step along the long axis, and step the short
     axis whenever the accumulated error passes half a pixel */
  int16_t dx = (x1 > x0) ? (int16_t)(x1 - x0) : (int16_t)(x0 - x1);
  int16_t dy = (y1 > y0) ? (int16_t)(y0 - y1) : (int16_t)(y1 - y0);
  int16_t sx = (x0 < x1) ? 1 : -1;
  int16_t sy = (y0 < y1) ? 1 : -1;
  int32_t err = (int32_t)dx + dy;

  for (;;)
  {
    if ((x0 >= 0) && (y0 >= 0))
    {
      SharpLCD_DrawPixel((uint16_t)x0, (uint16_t)y0, color);
    }
    if ((x0 == x1) && (y0 == y1))
    {
      break;
    }
    int32_t e2 = 2 * err;   /* both tests must use the error from BEFORE this step */

    if (e2 >= dy)
    {
      err += dy;
      x0 = (int16_t)(x0 + sx);
    }
    if (e2 <= dx)
    {
      err += dx;
      y0 = (int16_t)(y0 + sy);
    }
  }
}
