/**
  ******************************************************************************
  * @file    settings.c
  * @brief   Settings storage in the last flash page, with a CRC check.
  ******************************************************************************
  */
#include "settings.h"
#include "main.h"
#include <string.h>

#define SETTINGS_MAGIC     0x454C4F44UL   /* "ELOD" */
#define SETTINGS_VERSION   1UL

/* What is actually written: header + settings + CRC, padded to 8 bytes
   because the G4 programs flash 64 bits at a time */
typedef struct
{
  uint32_t magic;
  uint32_t version;
  uint32_t size;
  uint32_t reserved;
  Settings data;
  uint32_t crc;
  uint32_t pad;
} SettingsRecord;

/* Flash is programmed 8 bytes at a time */
_Static_assert((sizeof(SettingsRecord) % 8U) == 0U, "SettingsRecord must be a multiple of 8 bytes");

static Settings live;
static Settings saved;   /* copy of what is in flash, to skip needless writes */

/* Linker-script symbols: where the program image ends in flash */
extern uint32_t _sidata;
extern uint32_t _sdata;
extern uint32_t _edata;

Settings *Settings_Get(void)
{
  return &live;
}

void Settings_SetDefaults(Settings *s)
{
  memset(s, 0, sizeof(*s));
  s->v_gain = 1.0f;
  s->v_offset = 0.0f;
  for (uint32_t k = 0; k < N_CH; k++)
  {
    s->i_gain[k] = 1.0f;
  }
  s->cc_amps = 1.0f;
  s->cp_watts = 10.0f;
  s->cr_ohms = 10.0f;
  s->sweep_start_a = 0.0f;
  s->sweep_stop_a = 3.0f;
  s->sweep_points = 31;
  s->sweep_dwell_ms = 200;
  s->profile_id = 0;
  s->profile_repeats = 1;
  s->profile_peak_a = 2.0f;
  s->therm_start_w = 10.0f;
  s->therm_step_w = 10.0f;
  s->therm_max_w = 60.0f;
  s->therm_min_hold_s = 120;
  s->uv_cutoff_v = 0.0f;
  s->p_limit_w = P_MAX;
  s->log_rate = LOG_OFF;
  s->fan_mode = FAN_AUTO;
  s->trim_on = 1;
}

/* Standard CRC-32 (the one zip files use), bit by bit: small and plenty fast */
static uint32_t crc32(const void *data, uint32_t len)
{
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFUL;

  while (len-- != 0U)
  {
    crc ^= *p++;
    for (uint32_t b = 0; b < 8U; b++)
    {
      crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
    }
  }
  return ~crc;
}

/* The G474 can run its 512 KB flash as two 256 KB banks of 2 KB pages
   (DBANK = 1, the factory default) or one bank of 4 KB pages */
static bool dual_bank(void)
{
  return (FLASH->OPTR & FLASH_OPTR_DBANK) != 0U;
}

static uint32_t page_size(void)
{
  return dual_bank() ? 2048U : 4096U;
}

static uint32_t settings_addr(void)
{
  return FLASH_BASE + (512U * 1024U) - page_size();
}

static bool image_clear_of_settings(void)
{
  uint32_t image_end = (uint32_t)&_sidata + ((uint32_t)&_edata - (uint32_t)&_sdata);
  return image_end <= settings_addr();
}

static bool sane(const Settings *s)
{
  /* Reject obviously corrupt values even if the CRC passed */
  return (s->v_gain > 0.5f) && (s->v_gain < 1.5f) &&
         (s->sweep_points >= 2U) && (s->sweep_points <= SEQ_MAX_POINTS) &&
         (s->p_limit_w > 0.0f) && (s->p_limit_w <= P_MAX);
}

bool Settings_Load(void)
{
  const SettingsRecord *rec = (const SettingsRecord *)settings_addr();

  Settings_SetDefaults(&live);
  saved = live;

  if ((rec->magic != SETTINGS_MAGIC) || (rec->version != SETTINGS_VERSION) ||
      (rec->size != sizeof(Settings)) ||
      (rec->crc != crc32(&rec->data, sizeof(Settings))) || !sane(&rec->data))
  {
    return false;
  }
  live = rec->data;
  saved = live;
  return true;
}

bool Settings_Save(void)
{
  SettingsRecord rec;
  FLASH_EraseInitTypeDef erase = { 0 };
  uint32_t page_error = 0;
  uint32_t addr = settings_addr();
  const uint64_t *words = (const uint64_t *)&rec;
  HAL_StatusTypeDef status;

  if (memcmp(&live, &saved, sizeof(Settings)) == 0)
  {
    return true;   /* nothing changed */
  }
  if (!image_clear_of_settings())
  {
    return false;  /* program has grown into the settings page */
  }

  memset(&rec, 0xFF, sizeof(rec));
  rec.magic = SETTINGS_MAGIC;
  rec.version = SETTINGS_VERSION;
  rec.size = sizeof(Settings);
  rec.reserved = 0;
  rec.data = live;
  rec.crc = crc32(&rec.data, sizeof(Settings));

  erase.TypeErase = FLASH_TYPEERASE_PAGES;
  erase.Banks = dual_bank() ? FLASH_BANK_2 : FLASH_BANK_1;
  erase.Page = 127U;   /* last page of the bank in both layouts */
  erase.NbPages = 1U;

  HAL_FLASH_Unlock();
  __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);
  status = HAL_FLASHEx_Erase(&erase, &page_error);
  for (uint32_t i = 0; (status == HAL_OK) && (i < (sizeof(rec) / 8U)); i++)
  {
    status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr + (i * 8U), words[i]);
  }
  HAL_FLASH_Lock();

  if (status != HAL_OK)
  {
    return false;
  }
  saved = live;
  return memcmp((const void *)addr, &rec, sizeof(rec)) == 0;
}
