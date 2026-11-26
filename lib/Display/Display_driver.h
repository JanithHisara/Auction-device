#ifndef DISPLAY_DRIVER_H
#define DISPLAY_DRIVER_H

#include <Arduino.h>
#include <lvgl.h>
#include "Display_hal.h"

// =========================================================================
// Driver Function Declarations
// =========================================================================

bool Display_init();
void Display_flushCB(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* color_p);

#endif // DISPLAY_DRIVER_H
