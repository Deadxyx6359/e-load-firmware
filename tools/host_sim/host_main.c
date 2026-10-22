/**
  ******************************************************************************
  * @file    host_main.c
  * @brief   Runs the real e-load firmware (app, control, sequencer, sim, UI,
  *          display driver, settings, console) on a PC, driven by a test
  *          script, so it can be checked without the Nucleo or the PCB.
  *
  * Usage:  host_sim.exe <script.txt> <screenshot folder>
  *
  * Script commands (one per line, '#' starts a comment):
  *   run <ms>                     advance simulated time
  *   run_until <STATE> <max_ms>   run until the app reaches STATE
  *   send <text>                  type a line into the serial console
  *   expect state <STATE>         app state is STATE
  *   expect fault <text>          active fault name contains text ("None" = none)
  *   expect output <0|1>          load output on/off
  *   expect limited <0|1>         target was cut back by a limit
  *   expect result <0|1>          a sweep/test result is available
  *   near <QTY> <value> <tol>     a reading is within +/- tol of value
  *   shot <name>                  save the display as <folder>/<name>.pgm
  *   button                       press the Nucleo's blue button
  *   reload                       reload settings from (simulated) flash
  *   toggle <0|1>  encoder <0|1>  front-panel toggle / encoder present
  *   note <text>                  print a heading
  *   stats                        print display / watchdog / flash counters
  *
  * Quantities for "near": V I P I1 I2 I3 ITRUE VTRUE TSINK TJ TRIM SET
  * ITARGET FAN PCH R1 R2 N FITA FITB CCSET (R1/R2 = result summaries:
  * sweep Voc/Rint, profile Ah/Wh, thermal R_sink/P_max).
  ******************************************************************************
  */
#include "main.h"
#include "host_sim.h"
#include "app.h"
#include "control.h"
#include "sequencer.h"
#include "settings.h"
#include "sim_load.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <fcntl.h>
#include <io.h>

extern SPI_HandleTypeDef hspi1;
extern I2C_HandleTypeDef hi2c1;

static const char *shot_dir = ".";
static int fails;
static int checks;
static int line_no;

static void step_ms(void)
{
  host_ms++;
  host_adc_tick();      /* TIM6 -> ADC -> DMA complete -> Control_Tick() */
  App_Task();           /* main loop */
}

static void run_ms(uint32_t ms)
{
  for (uint32_t k = 0; k < ms; k++)
  {
    step_ms();
  }
}

static void fail(const char *fmt, const char *a, double got, double want)
{
  fails++;
  printf("TEST FAIL (script line %d): ", line_no);
  printf(fmt, a, got, want);
  printf("\n");
}

static int state_by_name(const char *name)
{
  for (int s = 0; s < ST_COUNT; s++)
  {
    if (strcmp(App_StateName((AppState)s), name) == 0)
    {
      return s;
    }
  }
  return -1;
}

static bool quantity(const char *q, double *out)
{
  CtrlStatus cs;
  const SeqResult *r = Seq_Result();

  Control_GetStatus(&cs);
  if      (strcmp(q, "V") == 0)       { *out = cs.avg.v; }
  else if (strcmp(q, "I") == 0)       { *out = cs.avg.i; }
  else if (strcmp(q, "P") == 0)       { *out = cs.avg.p; }
  else if (strcmp(q, "I1") == 0)      { *out = cs.avg.i_ch[0]; }
  else if (strcmp(q, "I2") == 0)      { *out = cs.avg.i_ch[1]; }
  else if (strcmp(q, "I3") == 0)      { *out = cs.avg.i_ch[2]; }
  else if (strcmp(q, "ITRUE") == 0)   { *out = Sim_TotalCurrent(); }
  else if (strcmp(q, "VTRUE") == 0)   { *out = Sim_DutVolts(); }
  else if (strcmp(q, "TSINK") == 0)   { *out = cs.avg.t_sink; }
  else if (strcmp(q, "TS1") == 0)     { *out = cs.avg.t_sinks[0]; }
  else if (strcmp(q, "TS2") == 0)     { *out = cs.avg.t_sinks[1]; }
  else if (strcmp(q, "TS3") == 0)     { *out = cs.avg.t_sinks[2]; }
  else if (strcmp(q, "FAULTCH") == 0) { *out = cs.fault_ch; }
  else if (strcmp(q, "DUTLIM") == 0)  { *out = cs.dut_limited ? 1.0f : 0.0f; }
  else if (strcmp(q, "TJ") == 0)      { *out = cs.tj_est; }
  else if (strcmp(q, "TRIM") == 0)    { *out = cs.trim; }
  else if (strcmp(q, "SET") == 0)     { *out = cs.setpoint; }
  else if (strcmp(q, "ITARGET") == 0) { *out = cs.i_target; }
  else if (strcmp(q, "FAN") == 0)     { *out = cs.fan_pct; }
  else if (strcmp(q, "PCH") == 0)     { *out = cs.p_ch_allowed; }
  else if (strcmp(q, "R1") == 0)      { *out = r->summary1; }
  else if (strcmp(q, "R2") == 0)      { *out = r->summary2; }
  else if (strcmp(q, "N") == 0)       { *out = r->n; }
  else if (strcmp(q, "FITA") == 0)    { *out = r->fit_a; }
  else if (strcmp(q, "FITB") == 0)    { *out = r->fit_b; }
  else if (strcmp(q, "CCSET") == 0)   { *out = Settings_Get()->cc_amps; }
  else                                { return false; }
  return true;
}

static void print_stats(void)
{
  printf("HOST STATS: %lu control ticks, %lu watchdog feeds, %lu display lines sent "
         "(%lu SPI bytes = %.1f s of bus time at 1.33 MHz), %lu panel protocol errors, "
         "VCOM toggled %lu times (longest gap %lu ms), %lu flash erases, %lu flash errors\n",
         (unsigned long)host_stats.adc_ticks, (unsigned long)host_stats.wdg_refreshes,
         (unsigned long)host_stats.panel_lines, (unsigned long)host_stats.spi_bytes,
         host_stats.spi_bytes * 8.0 / 1.328125e6, (unsigned long)host_stats.panel_errors,
         (unsigned long)host_stats.vcom_toggles, (unsigned long)host_stats.vcom_max_gap_ms,
         (unsigned long)host_stats.flash_erases, (unsigned long)host_stats.flash_errors);
}

static void run_line(char *line)
{
  char *cmd = strtok(line, " \t\r\n");
  char *a1;
  char *a2;
  char *a3;

  if ((cmd == NULL) || (cmd[0] == '#'))
  {
    return;
  }
  a1 = strtok(NULL, " \t\r\n");

  if (strcmp(cmd, "run") == 0)
  {
    run_ms((uint32_t)strtoul(a1, NULL, 10));
  }
  else if (strcmp(cmd, "run_until") == 0)
  {
    int want = state_by_name(a1);
    uint32_t max = (uint32_t)strtoul(strtok(NULL, " \t\r\n"), NULL, 10);
    uint32_t t = 0;
    checks++;
    while (((int)App_Context()->state != want) && (t < max))
    {
      step_ms();
      t++;
    }
    if ((int)App_Context()->state != want)
    {
      fails++;
      printf("TEST FAIL (script line %d): state %s not reached in %lu ms (now %s)\n", line_no, a1,
             (unsigned long)max, App_StateName(App_Context()->state));
    }
    else
    {
      printf("HOST: reached %s after %lu ms\n", a1, (unsigned long)t);
    }
  }
  else if (strcmp(cmd, "send") == 0)
  {
    char *rest = a1 + strlen(a1) + 1;
    char text[128];
    /* strtok put a NUL after the first word: rebuild the whole line */
    snprintf(text, sizeof(text), "%s%s%s", a1, ((rest[0] != '\0') && (rest[0] != '\n')) ? " " : "", rest);
    text[strcspn(text, "\r\n")] = '\0';
    printf("> %s\n", text);
    host_console_send(text);
    run_ms(20);   /* queued key presses are handled one per main-loop pass */
  }
  else if ((strcmp(cmd, "expect") == 0) && (a1 != NULL))
  {
    CtrlStatus cs;
    a2 = strtok(NULL, "\r\n");
    Control_GetStatus(&cs);
    checks++;
    if (strcmp(a1, "state") == 0)
    {
      if (strcmp(App_StateName(App_Context()->state), a2) != 0)
      {
        fails++;
        printf("TEST FAIL (script line %d): state is %s, expected %s\n", line_no,
               App_StateName(App_Context()->state), a2);
      }
    }
    else if (strcmp(a1, "fault") == 0)
    {
      if (strstr(Control_FaultName(cs.fault), a2) == NULL)
      {
        fails++;
        printf("TEST FAIL (script line %d): fault is '%s', expected '%s'\n", line_no,
               Control_FaultName(cs.fault), a2);
      }
    }
    else if (strcmp(a1, "output") == 0)
    {
      if ((cs.output_on ? 1 : 0) != atoi(a2))
      {
        fail("%s is %g, expected %g", "output", cs.output_on ? 1.0 : 0.0, atof(a2));
      }
    }
    else if (strcmp(a1, "limited") == 0)
    {
      if ((cs.limited ? 1 : 0) != atoi(a2))
      {
        fail("%s is %g, expected %g", "limited", cs.limited ? 1.0 : 0.0, atof(a2));
      }
    }
    else if (strcmp(a1, "result") == 0)
    {
      if ((Seq_Result()->valid ? 1 : 0) != atoi(a2))
      {
        fail("%s is %g, expected %g", "result valid", Seq_Result()->valid ? 1.0 : 0.0, atof(a2));
      }
    }
  }
  else if (strcmp(cmd, "near") == 0)
  {
    double got;
    double want;
    double tol;
    a2 = strtok(NULL, " \t\r\n");
    a3 = strtok(NULL, " \t\r\n");
    want = atof(a2);
    tol = atof(a3);
    checks++;
    if (!quantity(a1, &got))
    {
      fails++;
      printf("TEST FAIL (script line %d): unknown quantity %s\n", line_no, a1);
    }
    else if (fabs(got - want) > tol)
    {
      fails++;
      printf("TEST FAIL (script line %d): %s = %.5f, expected %.5f +/- %.5f\n", line_no, a1, got, want, tol);
    }
    else
    {
      printf("HOST: %s = %.5f (expected %.5f +/- %.5f) ok\n", a1, got, want, tol);
    }
  }
  else if (strcmp(cmd, "shot") == 0)
  {
    char path[260];
    snprintf(path, sizeof(path), "%s/%s.pgm", shot_dir, a1);
    if (!host_panel_save_pgm(path))
    {
      printf("HOST: could not write %s\n", path);
    }
  }
  else if (strcmp(cmd, "button") == 0)
  {
    BSP_PB_Callback(BUTTON_USER);
    step_ms();
  }
  else if (strcmp(cmd, "reload") == 0)
  {
    printf("HOST: Settings_Load() -> %s\n", Settings_Load() ? "loaded from flash" : "defaults");
  }
  else if (strcmp(cmd, "toggle") == 0)
  {
    host_toggle_on = (atoi(a1) != 0);
  }
  else if (strcmp(cmd, "encoder") == 0)
  {
    host_encoder_present = (atoi(a1) != 0);
  }
  else if (strcmp(cmd, "note") == 0)
  {
    char *rest = a1 + strlen(a1) + 1;
    printf("\n==== %s %s", a1, rest);
  }
  else if (strcmp(cmd, "stats") == 0)
  {
    print_stats();
  }
  else
  {
    fails++;
    printf("TEST FAIL (script line %d): unknown script command '%s'\n", line_no, cmd);
  }
}

int main(int argc, char **argv)
{
  FILE *f;
  char line[256];

  if (argc < 2)
  {
    printf("usage: host_sim <script.txt> [screenshot folder]\n");
    return 1;
  }
  if (argc >= 3)
  {
    shot_dir = argv[2];
  }
  f = fopen(argv[1], "r");
  if (f == NULL)
  {
    printf("cannot open %s\n", argv[1]);
    return 1;
  }
  /* The firmware already ends its lines with \r\n: stop Windows adding a 2nd \r */
  _setmode(_fileno(stdout), _O_BINARY);
  setvbuf(stdout, NULL, _IOLBF, 4096);

  host_flash_init();
  App_Init(&hspi1, &hi2c1);

  while (fgets(line, sizeof(line), f) != NULL)
  {
    line_no++;
    run_line(line);
  }
  fclose(f);

  print_stats();
  if (host_stats.panel_errors != 0U)
  {
    fails++;
    printf("TEST FAIL: the display model saw %lu protocol errors\n", (unsigned long)host_stats.panel_errors);
  }
  if (host_stats.vcom_max_gap_ms > 1000U)
  {
    fails++;
    printf("TEST FAIL: VCOM stayed the same for %lu ms (panel needs ~1 Hz)\n",
           (unsigned long)host_stats.vcom_max_gap_ms);
  }
  printf("\nHOST RESULT: %d checks, %d failed\n", checks, fails);
  return (fails == 0) ? 0 : 3;
}
