#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

#define WEB_LOG_PORT 8080

// Initialize WebLog ring buffer and WebServer
void WebLog_init();

// Handle incoming HTTP client requests (called periodically)
void WebLog_handle();

// Feed raw log data into the ring buffer (called by __wrap_uartWriteBuf)
void WebLog_feed(const char* data, size_t len);

// Spawn the FreeRTOS background task for WebLog
bool WebLog_startTask();
