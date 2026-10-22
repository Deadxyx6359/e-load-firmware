/**
  ******************************************************************************
  * @file    console.h
  * @brief   Text commands typed into a serial terminal (COM port, 115200).
  *          Used for calibration against a multimeter, for driving the
  *          simulated load, and for testing without touching the encoder.
  *          Type "help" for the list.
  ******************************************************************************
  */
#ifndef CONSOLE_H
#define CONSOLE_H

void Console_Init(void);

/* Processes any complete lines received (call from the main loop) */
void Console_Task(void);

/* Called from LPUART1_IRQHandler (stm32g4xx_it.c) for each received byte */
void Console_UartIrq(void);

/* Prints "# text" */
void Console_Message(const char *text);

#endif /* CONSOLE_H */
