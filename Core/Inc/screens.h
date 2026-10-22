/**
  ******************************************************************************
  * @file    screens.h
  * @brief   Draws the screen for whichever state the app is in. Only draws:
  *          all decisions are made in app.c.
  ******************************************************************************
  */
#ifndef SCREENS_H
#define SCREENS_H

#include "app.h"

void Screens_Draw(const AppContext *c);

#endif /* SCREENS_H */
