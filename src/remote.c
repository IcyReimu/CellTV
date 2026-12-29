/* The buttons of the PS3's BD remote control. Television remotes that work over HDMI send the same codes. GPL-3.0-or-later. */
#include "celltv.h"

unsigned remote_key(unsigned code)
{
    switch (code) {
    case 0x54: return K_UP;     case 0x56: return K_DOWN;    case 0x57: return K_LEFT;    case 0x55: return K_RIGHT;
    case 0x0B: case 0x5E: return K_OK;                       /* Enter, Cross */
    case 0x0E: case 0x5D: return K_BACK;                     /* Return, Circle */
    case 0x5F: return K_SQUARE; case 0x5C: return K_TRI;
    case 0x5A: return K_L1;     case 0x5B: return K_R1;      case 0x58: return K_L2;      case 0x59: return K_R2;
    case 0x53: return K_START;  case 0x50: return K_SELECT;
    case 0x32: return K_PLAY;   case 0x39: return K_PAUSE;   case 0x38: return K_STOP;
    case 0x33: case 0x60: return K_REW;                      /* Scan, Slow */
    case 0x34: case 0x61: return K_FWD;
    case 0x30: return K_PREV;   case 0x31: return K_NEXT;
    case 0x63: return K_SUBS;   case 0x64: return K_AUDIO;   case 0x70: return K_INFO;
    case 0x40: return K_MENU;   case 0x1A: return K_HOME;    /* Pop up menu, Top menu */
    case 0x81: return K_SQUARE; case 0x82: return K_TRI;     /* red, green */
    case 0x83: return K_L2;     case 0x80: return K_START;   /* yellow, blue */
    case 0x1030: return K_CH_UP; case 0x1031: return K_CH_DOWN; case 0x1053: return K_START;
    }
    return 0;
}
