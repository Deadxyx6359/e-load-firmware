/*This file is to hold every number that
comes from the hardware in one place.*/

#ifndef ELOAD_CONFIG_H
#define ELOAD_CONFIG_H

/* ---- Build options ---- */

#define ELOAD_SIMULATION 1 //eload sim? 
#define ELOAD_TOGGLE_FITTED 0 // 0/I connected?
#define ELOAD_NTC_CODE_INCL 1 // Termister?
#define ELOAD_FAN_FITTED 0 // Fan?

/* ---- Timing ---- */

#define CTRL_RATE_HZ 1000U  //TIM6
#define CTRL_DT_S (1.0f/(float)CTRL_RATE_HZ) //time for one tick
#define UI_LIVE_REFRESH_MS 250U //screen refresh
#define UI_VCOM_MS 500U //flip VCOM this often
#define LOAD_DETECT_MS 500U /*How long DUT V must 
be present before running*/
#define DISCONNECT_MS 500U//How long until unplugged
#define ENCODER_RETRY_MS 2000U//encoder failure retry

/* ---- Hardware scaling (week-7 schematic) ---- */
#define N_CH 3U //How many channel sheets
#define SHUNT_OHMS 0.1f//Shunt 
#define IMON_GAIN  (1.0f + (19.1f / 1.0f)) //1+R15/R12  
#define SET_DIVIDER ((29.4f + 1.0f) / 1.0f)//(R20 + R27) / R27
#define VMON_RATIO (10.0f / (90.9f + 10.0f))//R29 / (R24 + R29)
#define DAC_V_PER_A (SHUNT_OHMS * SET_DIVIDER / (float)N_CH) //DAC V / A_total
#define NTC_R_FIXED 10000.0f//R28
#define NTC_R25 10000.0f//NTC R at 25C
#define NTC_BETA 3950.0f//Beta from NTC datasheet
#define N_NTC 3U //NTCs fitted: 1 = heatsink 1 only (J1-10), 3 = one per heatsink (J1-10/11/12)     

/* ---- Limits ---- */

#define I_MAX 3.0f //system max A
#define V_MAX 24.0f //system max V
#define P_MAX (I_MAX * V_MAX) //system max P
#define P_CH_MAX 24.0f //Channel max P
#define V_TRIP 30.0f //V_MAX w/ headroom
#define I_CH_TRIP 1.25f //Channel max I

#define TJ_MAX_C 125.0f //target junction limit (abs max 150)
#define THETA_JC_CS 0.52f //jc 0.31 + cs 0.21, C/W
#define THETA_SA 2.8f //Ohmite C2A-XT4-46E, C/W
#define T_SINK_WARN_C 85.0f //back off / end thermal test
#define T_SINK_TRIP_C 100.0f //heatsink trip
#define T_AMBIENT_DESIGN_C 40.0f //ambient

#define V_PRESENT_V 1.0f //DUT connected above this

#define SLEW_A_PER_S 10.0f //setpoint ramp rate
#define TRIM_KI 2.0f //trim correction speed, 1/s
#define TRIM_LIMIT_A 0.30f //max trim correction

#define FAN_MIN_PCT 30.0f //lowest duty that spins
#define FAN_START_C 35.0f //fan starts ramping
#define FAN_FULL_C 70.0f //fan at 100%

/* ---- Protection timers (ms) ---- */
#define OV_TRIP_MS 10U //over-voltage
#define OC_TRIP_MS 5U //over-current, total or channel
#define OP_TRIP_MS 100U //over-power, total or channel
#define OT_TRIP_MS 500U //over-temp, NTC fault
#define REG_TRIP_MS 300U //I higher than commanded
#define NOCUR_TRIP_MS 1000U //V present, no I
#define IMBAL_TRIP_MS 1000U //channel off its share
#define UNCMD_TRIP_MS 100U //I flowing while off
#define UNCMD_CURRENT_A 0.15f //I while off = fault
#define REG_MARGIN_A 0.10f //allowed excess (+10% of set)
#define IMBAL_MARGIN_A 0.15f //allowed off-share (+10% of share)

/* ---- Firmware ---- */
#define ELOAD_FW_VERSION "1.0" //shown on boot screen + serial
#define SEQ_MAX_POINTS 128U //most points a sweep/test keeps

/* ELOAD_FAN_FITTED: 1 = fan driven from FAN_PWM (D9) through a
   transistor. 0 = fan wired straight to +12V (J4 on the week-7
   schematic), so it always runs at 100% and PWM is ignored. */

#endif /* ELOAD_CONFIG_H */