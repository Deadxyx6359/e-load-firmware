/**
  ******************************************************************************
  * @file    console.c
  * @brief   Serial command line (see console.h).
  *
  * Receiving: the LPUART1 "byte received" interrupt puts each byte into a
  * small ring buffer; Console_Task() collects them into a line and runs the
  * command when Enter arrives. Sending is plain printf.
  ******************************************************************************
  */
#include "console.h"
#include "app.h"
#include "board.h"
#include "settings.h"
#include "sim_load.h"
#include "datalog.h"
#include "stm32g4xx_nucleo.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RX_SIZE     128U
#define LINE_SIZE   64U
#define MAX_ARGS    4U

static volatile uint8_t rx_buf[RX_SIZE];
static volatile uint16_t rx_head;
static uint16_t rx_tail;
static char line[LINE_SIZE];
static uint16_t line_len;
static bool in_escape;   /* inside an ESC [ ... sequence from an arrow/Delete key */

void Console_Init(void)
{
  UART_HandleTypeDef *u = &hcom_uart[COM1];

  /* Interrupt on every received byte; printf keeps using blocking sends */
  __HAL_UART_ENABLE_IT(u, UART_IT_RXNE);
  HAL_NVIC_SetPriority(LPUART1_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(LPUART1_IRQn);
}

void Console_UartIrq(void)
{
  UART_HandleTypeDef *u = &hcom_uart[COM1];

  if (__HAL_UART_GET_FLAG(u, UART_FLAG_ORE))
  {
    __HAL_UART_CLEAR_OREFLAG(u);
  }
  while (__HAL_UART_GET_FLAG(u, UART_FLAG_RXNE))
  {
    uint8_t b = (uint8_t)(u->Instance->RDR & 0xFFU);
    uint16_t next = (uint16_t)((rx_head + 1U) % RX_SIZE);
    if (next != rx_tail)
    {
      rx_buf[rx_head] = b;
      rx_head = next;
    }
  }
}

void Console_Message(const char *text)
{
  printf("# %s\r\n", text);
}

static void help(void)
{
  printf("# Commands:\r\n");
  printf("#  status                 readings and control state\r\n");
  printf("#  key u|d|l|r|s|S ...    press Up/Down/Left/Right/Select, S = hold Select\r\n");
  printf("#  wheel <n>              turn the wheel n clicks (negative = back)\r\n");
  printf("#  log 0|1|10             CSV DATA lines off / 1 Hz / 10 Hz\r\n");
  printf("#  off                    output off now (like the blue button)\r\n");
  printf("#  power                  POWER_OFF event (shut down)\r\n");
  printf("#  dump                   resend the last result as CSV\r\n");
  printf("#  calv <volts>           voltage gain from a multimeter reading\r\n");
  printf("#  cali <amps> [ch]       current gain (total, or channel 1-3)\r\n");
  printf("#  calreset | save        gains back to 1.0 | save settings now (output off)\r\n");
#if ELOAD_SIMULATION
  printf("#  sim dut 0|1            disconnect / connect the simulated DUT\r\n");
  printf("#  sim voc|rint|ilim|ah|tamb|speed <value>\r\n");
  printf("#  sim short|open <ch>    fault a channel (0 = clear)\r\n");
  printf("#  sim ntc ok|open|short [n]  thermistor n (1-3) fault\r\n");
#endif
}

static void key_command(char **argv, uint32_t argc)
{
  AnoEvents ev;

  memset(&ev, 0, sizeof(ev));
  for (uint32_t a = 1; a < argc; a++)
  {
    for (const char *c = argv[a]; *c != '\0'; c++)
    {
      switch (*c)
      {
        case 'u': ev.pressed |= ANO_BIT(ANO_UP);    break;
        case 'd': ev.pressed |= ANO_BIT(ANO_DOWN);  break;
        case 'l': ev.pressed |= ANO_BIT(ANO_LEFT);  break;
        case 'r': ev.pressed |= ANO_BIT(ANO_RIGHT); break;
        case 's': ev.select_short = true;           break;
        case 'S': ev.select_long = true;            break;
        default:                                    break;
      }
      /* Queued one key at a time, so "key dds" moves twice then selects */
      App_InjectInput(&ev);
      memset(&ev, 0, sizeof(ev));
    }
  }
}

static void calibrate_voltage(float actual)
{
  CtrlStatus cs;
  Settings *s = Settings_Get();

  Control_GetStatus(&cs);
  if ((actual <= 0.0f) || (cs.avg.v < 1.0f))
  {
    Console_Message("calv: need a DUT voltage above 1 V and a positive reading");
    return;
  }
  s->v_gain *= actual / cs.avg.v;
  printf("# voltage gain now %.5f (was reading %.4f V)\r\n", (double)s->v_gain, (double)cs.avg.v);
}

static void calibrate_current(float actual, uint32_t ch)
{
  CtrlStatus cs;
  Settings *s = Settings_Get();
  float measured;

  Control_GetStatus(&cs);
  measured = (ch == 0U) ? cs.avg.i : cs.avg.i_ch[ch - 1U];
  if ((actual <= 0.0f) || (measured < 0.05f))
  {
    Console_Message("cali: need at least 50 mA flowing and a positive reading");
    return;
  }
  for (uint32_t k = 0; k < N_CH; k++)
  {
    if ((ch == 0U) || (ch == (k + 1U)))
    {
      s->i_gain[k] *= actual / measured;
    }
  }
  printf("# current gains now %.5f %.5f %.5f\r\n", (double)s->i_gain[0], (double)s->i_gain[1],
         (double)s->i_gain[2]);
}

#if ELOAD_SIMULATION
static void sim_command(char **argv, uint32_t argc)
{
  SimParams *p = Sim_Params();
  float v = (argc >= 3U) ? strtof(argv[2], NULL) : 0.0f;

  if (argc < 3U)
  {
    printf("# sim: DUT %s, Voc %.2f V, Rint %.3f ohm, Ilim %.2f A, battery %.2f Ah (used %.3f), "
           "ambient %.1f C, speed x%.0f\r\n", p->dut_connected ? "connected" : "removed",
           (double)p->voc, (double)p->rint, (double)p->ilimit, (double)p->capacity_ah,
           (double)Sim_AmpHoursUsed(), (double)p->t_ambient, (double)p->thermal_speedup);
    printf("# sim: heatsinks %.1f %.1f %.1f C, short ch %u, open ch %u, ntc %u\r\n",
           (double)Sim_SinkTemp(0), (double)Sim_SinkTemp(1), (double)Sim_SinkTemp(2),
           (unsigned)p->short_ch, (unsigned)p->open_ch, (unsigned)p->ntc);
    return;
  }
  if (strcmp(argv[1], "dut") == 0)        { p->dut_connected = (v != 0.0f); }
  else if (strcmp(argv[1], "voc") == 0)   { p->voc = v; }
  else if (strcmp(argv[1], "rint") == 0)  { p->rint = (v < 0.001f) ? 0.001f : v; }
  else if (strcmp(argv[1], "ilim") == 0)  { p->ilimit = v; }
  else if (strcmp(argv[1], "ah") == 0)    { p->capacity_ah = v; Sim_ResetBattery(); }
  else if (strcmp(argv[1], "tamb") == 0)  { p->t_ambient = v; }
  else if (strcmp(argv[1], "speed") == 0) { p->thermal_speedup = (v < 1.0f) ? 1.0f : v; }
  else if (strcmp(argv[1], "short") == 0) { p->short_ch = (uint8_t)v; }
  else if (strcmp(argv[1], "open") == 0)  { p->open_ch = (uint8_t)v; }
  else if (strcmp(argv[1], "ntc") == 0)
  {
    p->ntc = (strcmp(argv[2], "open") == 0) ? SIM_NTC_OPEN :
             ((strcmp(argv[2], "short") == 0) ? SIM_NTC_SHORT : SIM_NTC_OK);
    p->ntc_ch = (argc >= 4U) ? (uint8_t)strtoul(argv[3], NULL, 10) : 1U;
    if ((p->ntc_ch < 1U) || (p->ntc_ch > N_CH))
    {
      p->ntc_ch = 1U;
    }
  }
  else
  {
    Console_Message("sim: unknown setting");
    return;
  }
  Console_Message("ok");
}
#endif

static void run_command(char *text)
{
  char *argv[MAX_ARGS];
  uint32_t argc = 0;
  char *tok = strtok(text, " \t");

  while ((tok != NULL) && (argc < MAX_ARGS))
  {
    argv[argc++] = tok;
    tok = strtok(NULL, " \t");
  }
  if (argc == 0U)
  {
    return;
  }

  if (strcmp(argv[0], "help") == 0)
  {
    help();
  }
  else if (strcmp(argv[0], "status") == 0)
  {
    CtrlStatus cs;
    Control_GetStatus(&cs);
    Log_Status(&cs, App_StateName(App_Context()->state));
  }
  else if (strcmp(argv[0], "key") == 0)
  {
    key_command(argv, argc);
  }
  else if ((strcmp(argv[0], "wheel") == 0) && (argc >= 2U))
  {
    AnoEvents ev;
    memset(&ev, 0, sizeof(ev));
    ev.wheel = (int32_t)strtol(argv[1], NULL, 10);
    App_InjectInput(&ev);
  }
  else if ((strcmp(argv[0], "log") == 0) && (argc >= 2U))
  {
    int32_t r = (int32_t)strtol(argv[1], NULL, 10);
    Settings_Get()->log_rate = (r >= 10) ? LOG_10HZ : ((r >= 1) ? LOG_1HZ : LOG_OFF);
  }
  else if (strcmp(argv[0], "off") == 0)
  {
    Control_EmergencyOff();
    Console_Message("output off");
  }
  else if (strcmp(argv[0], "power") == 0)
  {
    App_PostEvent(EV_POWER_OFF);
  }
  else if (strcmp(argv[0], "dump") == 0)
  {
    Log_DumpResult(Seq_Result());
  }
  else if ((strcmp(argv[0], "calv") == 0) && (argc >= 2U))
  {
    calibrate_voltage(strtof(argv[1], NULL));
  }
  else if ((strcmp(argv[0], "cali") == 0) && (argc >= 2U))
  {
    uint32_t ch = (argc >= 3U) ? (uint32_t)strtoul(argv[2], NULL, 10) : 0U;
    calibrate_current(strtof(argv[1], NULL), (ch <= N_CH) ? ch : 0U);
  }
  else if (strcmp(argv[0], "calreset") == 0)
  {
    Settings *s = Settings_Get();
    s->v_gain = 1.0f;
    s->v_offset = 0.0f;
    for (uint32_t k = 0; k < N_CH; k++)
    {
      s->i_gain[k] = 1.0f;
    }
    Console_Message("gains reset to 1.0");
  }
  else if (strcmp(argv[0], "save") == 0)
  {
    CtrlStatus cs;
    Control_GetStatus(&cs);
    if (cs.output_on)
    {
      Console_Message("turn the output off first");
    }
    else
    {
      Console_Message(Settings_Save() ? "saved" : "save FAILED");
    }
  }
#if ELOAD_SIMULATION
  else if (strcmp(argv[0], "sim") == 0)
  {
    sim_command(argv, argc);
  }
#endif
  else
  {
    Console_Message("unknown command (try 'help')");
  }
}

void Console_Task(void)
{
  while (rx_tail != rx_head)
  {
    char c = (char)rx_buf[rx_tail];
    rx_tail = (uint16_t)((rx_tail + 1U) % RX_SIZE);

    if (in_escape)
    {
      /* sequences end with a letter or '~' (e.g. ESC [ 3 ~ for Delete) */
      if (((c >= 'A') && (c <= 'Z')) || ((c >= 'a') && (c <= 'z')) || (c == '~'))
      {
        in_escape = false;
      }
      continue;
    }
    if (c == 0x1B)
    {
      in_escape = true;
      continue;
    }

    if ((c == '\r') || (c == '\n'))
    {
      if (line_len > 0U)
      {
        line[line_len] = '\0';
        line_len = 0;
        run_command(line);
      }
    }
    else if ((c == '\b') || (c == 0x7F))
    {
      if (line_len > 0U)
      {
        line_len--;
      }
    }
    else if ((c < 0x20) || (c > 0x7E))
    {
      /* other control characters: ignore */
    }
    else if (line_len < (LINE_SIZE - 1U))
    {
      line[line_len++] = c;
    }
  }
}
