/* Stand-in for the ANO encoder driver on the PC. There is no I2C here, so the
   encoder reports no movement; tests press buttons through the serial
   console's "key" and "wheel" commands instead (App_InjectInput), which is
   the same path the firmware's console uses. */
#include "ano_input.h"
#include "host_sim.h"

bool host_encoder_present = true;

HAL_StatusTypeDef ANO_Init(I2C_HandleTypeDef *hi2c)
{
  (void)hi2c;
  return host_encoder_present ? HAL_OK : HAL_ERROR;
}

bool ANO_PollDue(void)
{
  return false;
}

HAL_StatusTypeDef ANO_Poll(AnoEvents *ev)
{
  (void)ev;
  return HAL_OK;
}

void ANO_IrqNotify(void) {}
int32_t ANO_GetPosition(void) { return 0; }
uint32_t ANO_GetIrqCount(void) { return 0; }
uint8_t ANO_GetHwId(void) { return 0x86U; }
uint32_t ANO_GetVersion(void) { return 5740UL << 16; }
bool ANO_IntPinLow(void) { return false; }
