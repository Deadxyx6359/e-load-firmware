#ifndef SHARP_LCD_H
#define SHARP_LCD_H

#include "main.h"

#define SHARP_LCD_WIDTH   400U
#define SHARP_LCD_HEIGHT  240U

#define SHARP_LCD_BLACK   0U
#define SHARP_LCD_WHITE   1U

void SharpLCD_Init(SPI_HandleTypeDef *hspi);

void SharpLCD_Fill(uint8_t color);
void SharpLCD_DrawPixel(uint16_t x, uint16_t y, uint8_t color);
void SharpLCD_DrawChar(uint16_t x, uint16_t y, char c, uint8_t color, uint8_t scale);
void SharpLCD_DrawString(uint16_t x, uint16_t y, const char *s, uint8_t color, uint8_t scale);

/* Extra drawing helpers used by the menu demo */
void SharpLCD_FillRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t color);
void SharpLCD_DrawRect(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t color);
void SharpLCD_InvertPixel(uint16_t x, uint16_t y);
uint16_t SharpLCD_TextWidth(const char *s, uint8_t scale);

/* When on, every pixel is flipped as it is sent (framebuffer is unchanged) */
void SharpLCD_SetInverted(uint8_t inverted);

void SharpLCD_DrawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t color);

/* Sends the lines that changed since the last call; returns how many.
   With nothing changed it just toggles VCOM, so it is safe to call often. */
uint16_t SharpLCD_Refresh(void);
void SharpLCD_ForceFullRefresh(void);
void SharpLCD_ClearDisplay(void);
void SharpLCD_ToggleVcom(void);

#endif /* SHARP_LCD_H */