#pragma once

#include <stdbool.h>
#include <stddef.h>

// ─── Lifecycle ─────────────────────────────────────────────────────────────────
bool        APMode_start();
void        APMode_stop();

// ─── Poll — must be called in a tight loop while AP is active ─────────────────
void        APMode_handle();

// ─── Status ───────────────────────────────────────────────────────────────────
const char* APMode_getAPIP();

// ─── Stored credentials ───────────────────────────────────────────────────────
bool APMode_hasSavedConfig();
void APMode_loadSavedSSID    (char* buf, size_t len);
void APMode_loadSavedPass    (char* buf, size_t len);
void APMode_loadDeviceId     (char* buf, size_t len);
