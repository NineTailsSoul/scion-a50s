#include <Library/GpioBankLib.h>

STATIC
EFI_GPIO_BANK
mGpioBanks[] = {
  // ALIVE (pinctrl_0 @ 0x11850000)
  { .CtrlNum = 0, .Id = BANK_ID_A, .Number = 0, .Offset = 0x00 },
  { .CtrlNum = 0, .Id = BANK_ID_A, .Number = 1, .Offset = 0x20 },
  { .CtrlNum = 0, .Id = BANK_ID_A, .Number = 2, .Offset = 0x40 },
  { .CtrlNum = 0, .Id = BANK_ID_Q, .Number = 0, .Offset = 0x60 },

  // FSYS (pinctrl_3 @ 0x13490000)
  { .CtrlNum = 1, .Id = BANK_ID_F, .Number = 0, .Offset = 0x00 },
  { .CtrlNum = 1, .Id = BANK_ID_F, .Number = 1, .Offset = 0x20 },

  // PERIC (pinctrl_4 @ 0x139B0000)
  { .CtrlNum = 2, .Id = BANK_ID_P, .Number = 0, .Offset = 0x00 },
  { .CtrlNum = 2, .Id = BANK_ID_P, .Number = 1, .Offset = 0x20 },
  { .CtrlNum = 2, .Id = BANK_ID_P, .Number = 2, .Offset = 0x40 },
  { .CtrlNum = 2, .Id = BANK_ID_P, .Number = 3, .Offset = 0x60 },

  // DISPAUD (pinctrl_2 @ 0x14A60000)
  { .CtrlNum = 3, .Id = BANK_ID_B, .Number = 0, .Offset = 0x00 },
  { .CtrlNum = 3, .Id = BANK_ID_B, .Number = 1, .Offset = 0x20 },
  { .CtrlNum = 3, .Id = BANK_ID_B, .Number = 2, .Offset = 0x40 }
};

VOID
GetGpioBanks (
  OUT EFI_GPIO_BANK **Bank,
  OUT UINT8          *Count)
{
  *Bank  = mGpioBanks;
  *Count = ARRAY_SIZE (mGpioBanks);
}
