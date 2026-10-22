/* Shared between the PC test files (not part of the firmware) */
#ifndef HOST_SIM_H
#define HOST_SIM_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
  uint32_t adc_ticks;          /* control-loop ticks run */
  uint32_t wdg_refreshes;      /* watchdog feeds from App_Task */
  uint32_t resets;             /* NVIC_SystemReset requests */
  uint32_t spi_bytes;          /* bytes sent to the display */
  uint32_t panel_lines;        /* display lines written */
  uint32_t panel_clears;
  uint32_t panel_errors;       /* protocol mistakes seen by the panel model */
  uint32_t vcom_toggles;
  uint32_t vcom_max_gap_ms;    /* longest time VCOM stayed the same */
  uint32_t flash_erases;
  uint32_t flash_errors;
} HostStats;

extern uint32_t host_ms;
extern HostStats host_stats;
extern bool host_toggle_on;
extern bool host_load_en;
extern bool host_encoder_present;

void host_adc_tick(void);
void host_flash_init(void);
void host_console_send(const char *line);
bool host_panel_pixel_white(uint32_t x, uint32_t y);
bool host_panel_save_pgm(const char *path);
uint32_t host_dac_code(void);

#endif
