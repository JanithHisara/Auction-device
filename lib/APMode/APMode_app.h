#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stdbool.h>
#include <stddef.h>

// ─── FreeRTOS task entry point ────────────────────────────────────────────────
void APMode_app(void* pvParameters);

// ─── Task handle (extern — defined in APMode_app.cpp) ────────────────────────
extern TaskHandle_t APModeAppHandle;

// ─── Public API ───────────────────────────────────────────────────────────────
bool APMode_app_start();
void APMode_app_stop();
bool APMode_app_isRunning();

// ─── Credential helpers (delegate to driver) ──────────────────────────────────
bool APMode_app_hasSavedConfig();
void APMode_app_loadCredentials(char* ssid, char* pass, char* deviceId, size_t len);
