#ifndef OTA_APP_H
#define OTA_APP_H

#include <Arduino.h>
#include "OTA_driver.h"

// =========================================================================
// FreeRTOS OTA Application Task & State Interface
// =========================================================================

extern TaskHandle_t OTAAppHandle;

bool OTA_app_init();
bool OTA_app_isActive();
void OTA_app_getProgress(OTAProgress* out);
void OTA_app_requestAndReboot();
void OTA_app(void* pvParameters);

#endif // OTA_APP_H
