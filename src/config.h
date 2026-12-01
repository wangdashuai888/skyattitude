#pragma once
// SkyAttitude prototype; hardware definitions and display stack from SkyGlass.
#include "boards/waveshare_s3_amoled_175.h"
#define FW_VERSION "0.1.9"
#define BRIGHTNESS_DEFAULT 200
#define UI_DESIGN_W 466
#define UI_S(v) (((int)(v) * SCREEN_W) / UI_DESIGN_W)
