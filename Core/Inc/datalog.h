/**
  ******************************************************************************
  * @file    datalog.h
  * @brief   Everything printed to the PC over the ST-LINK virtual COM port
  *          (115200 baud). Every line starts with a tag so a PC script can
  *          sort them:
  *
  *   DATA,...     live measurements at the Settings > Serial log rate
  *   STATE,...    every state machine transition
  *   RESULT,...   a finished sweep / profile / thermal test as CSV
  *   FAULT,...    a protection trip
  *   #...         human-readable messages
  ******************************************************************************
  */
#ifndef DATALOG_H
#define DATALOG_H

#include <stdbool.h>
#include <stdint.h>
#include "control.h"
#include "sequencer.h"

void Log_Banner(bool settings_loaded, bool encoder_ok);
void Log_Task(const CtrlStatus *cs, const char *state, uint32_t now);
void Log_Transition(uint32_t ms, const char *from, const char *event, const char *to);
void Log_DumpResult(const SeqResult *r);
void Log_Fault(const CtrlStatus *cs);
void Log_Zero(void);
void Log_Status(const CtrlStatus *cs, const char *state);

#endif /* DATALOG_H */
