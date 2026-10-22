/* PC test version of the Nucleo board support header: only what the e-load
   modules use (the blue button type and the virtual COM port handle). */
#ifndef STM32G4XX_NUCLEO_H
#define STM32G4XX_NUCLEO_H

typedef enum { BUTTON_USER = 0 } Button_TypeDef;
typedef enum { COM1 = 0 } COM_TypeDef;

extern UART_HandleTypeDef hcom_uart[1];

void BSP_PB_Callback(Button_TypeDef Button);

#endif
