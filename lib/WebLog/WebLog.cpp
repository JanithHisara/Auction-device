#include "WebLog.h"
#include <WebServer.h>
#include <WiFi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// =========================================================================
// Wireless Serial Monitor (WebServer on Port 8080)
// Captures all Serial output via linker wrapper (__wrap_uartWriteBuf) into
// a 4 KB circular buffer and serves incremental JSON logs to /poll.
// =========================================================================

#define WEB_LOG_BUFFER_SIZE 4096

// ─── Ring Buffer ──────────────────────────────────────────────────────────────
static char s_buffer[WEB_LOG_BUFFER_SIZE];
static uint32_t s_head = 0;             // Position of next write
static uint32_t s_totalWritten = 0;     // Monotonic counter of all bytes ever logged
static portMUX_TYPE s_logMux = portMUX_INITIALIZER_UNLOCKED;
static char s_tempBuf[WEB_LOG_BUFFER_SIZE];

static WebServer s_server(WEB_LOG_PORT);
static bool s_serverStarted = false;
static TaskHandle_t s_taskHandle = nullptr;

// ─── Linker Hook for Hardware Serial ─────────────────────────────────────────
extern "C" size_t __real_uartWriteBuf(void* uart, const uint8_t* data, size_t len);
extern "C" size_t __wrap_uartWriteBuf(void* uart, const uint8_t* data, size_t len) {
    size_t result = __real_uartWriteBuf(uart, data, len);
    if (data && len > 0) {
        WebLog_feed(reinterpret_cast<const char*>(data), len);
    }
    return result;
}

// ─── Feed log into Ring Buffer ────────────────────────────────────────────────
void WebLog_feed(const char* data, size_t len) {
    if (!data || len == 0) return;

    portENTER_CRITICAL(&s_logMux);
    for (size_t i = 0; i < len; i++) {
        s_buffer[s_head] = data[i];
        s_head = (s_head + 1) % WEB_LOG_BUFFER_SIZE;
        s_totalWritten++;
    }
    portEXIT_CRITICAL(&s_logMux);
}

// ─── Embedded Web Terminal HTML ───────────────────────────────────────────────
static const char PAGE_HTML[] PROGMEM = R"rawhtml(
<!DOCTYPE html>
<html lang="en">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>AuctionHub — Wireless Serial Monitor</title>
  <style>
    * { box-sizing: border-box; margin: 0; padding: 0; }
    body {
      background-color: #0f1117;
      color: #00ff88;
      font-family: 'Consolas', 'Monaco', 'Courier New', monospace;
      display: flex;
      flex-direction: column;
      height: 100vh;
      overflow: hidden;
    }
    header {
      background-color: #1a1d27;
      border-bottom: 1px solid #2d3348;
      padding: 10px 16px;
      display: flex;
      flex-wrap: wrap;
      align-items: center;
      justify-content: space-between;
      gap: 10px;
    }
    .title-group {
      display: flex;
      align-items: center;
      gap: 10px;
    }
    .badge {
      display: inline-block;
      width: 10px;
      height: 10px;
      border-radius: 50%;
      background-color: #00ff88;
      box-shadow: 0 0 8px #00ff88;
      animation: pulse 2s infinite;
    }
    .badge.offline { background-color: #ff3366; box-shadow: 0 0 8px #ff3366; animation: none; }
    @keyframes pulse { 0% { opacity: 1; } 50% { opacity: 0.4; } 100% { opacity: 1; } }
    h1 {
      font-size: 15px;
      font-weight: 600;
      color: #ffffff;
      letter-spacing: 0.5px;
    }
    .stats {
      font-size: 12px;
      color: #8b9bb4;
      display: flex;
      gap: 14px;
    }
    .stats span { color: #ffffff; }
    .controls {
      display: flex;
      align-items: center;
      gap: 8px;
    }
    button, input[type="text"] {
      background-color: #262a3b;
      border: 1px solid #3d4460;
      color: #ffffff;
      padding: 6px 12px;
      font-size: 12px;
      border-radius: 5px;
      font-family: inherit;
      outline: none;
      cursor: pointer;
    }
    input[type="text"] {
      width: 160px;
      cursor: text;
    }
    input[type="text"]::placeholder { color: #65718a; }
    button:hover { background-color: #353b52; border-color: #00ff88; }
    button.active { background-color: #00ff88; color: #0f1117; font-weight: bold; }
    #console {
      flex: 1;
      overflow-y: auto;
      padding: 12px 16px;
      font-size: 13px;
      line-height: 1.45;
      white-space: pre-wrap;
      word-break: break-all;
    }
    .log-line { display: block; }
    .log-err { color: #ff4d6d; }
    .log-warn { color: #ffb703; }
    .log-ws { color: #38bdf8; }
    .log-api { color: #a78bfa; }
  </style>
</head>
<body>
  <header>
    <div class="title-group">
      <div id="dot" class="badge"></div>
      <h1>AUCTIONHUB WIRELESS SERIAL</h1>
    </div>
    <div class="stats">
      <div>IP: <span id="stat-ip">--</span></div>
      <div>RAM: <span id="stat-heap">-- KB</span></div>
      <div>UPTIME: <span id="stat-up">-- s</span></div>
    </div>
    <div class="controls">
      <input type="text" id="filter" placeholder="Filter logs (e.g. [WS])...">
      <button id="btn-scroll" class="active" onclick="toggleScroll()">Auto-Scroll: ON</button>
      <button onclick="clearConsole()">Clear</button>
      <button onclick="copyLogs()">Copy All</button>
    </div>
  </header>
  <div id="console"></div>

  <script>
    let offset = 0;
    let autoScroll = true;
    let logsHistory = [];
    const term = document.getElementById('console');
    const dot = document.getElementById('dot');
    const filterInput = document.getElementById('filter');

    filterInput.addEventListener('input', () => renderLogs());

    function toggleScroll() {
      autoScroll = !autoScroll;
      const btn = document.getElementById('btn-scroll');
      btn.textContent = 'Auto-Scroll: ' + (autoScroll ? 'ON' : 'OFF');
      btn.className = autoScroll ? 'active' : '';
    }

    function clearConsole() {
      logsHistory = [];
      term.innerHTML = '';
    }

    function copyLogs() {
      const text = logsHistory.join('');
      navigator.clipboard.writeText(text).then(() => {
        alert('Copied ' + logsHistory.length + ' log entries to clipboard!');
      });
    }

    function renderLogs() {
      const q = filterInput.value.toLowerCase();
      let html = '';
      for (const line of logsHistory) {
        if (!q || line.toLowerCase().includes(q)) {
          let cls = 'log-line';
          if (line.includes('E (') || line.includes('error') || line.includes('Error') || line.includes('failed') || line.includes('rejected')) cls += ' log-err';
          else if (line.includes('W (') || line.includes('warn') || line.includes('WARNING')) cls += ' log-warn';
          else if (line.includes('[WS]') || line.includes('[TRANSPORT]')) cls += ' log-ws';
          else if (line.includes('[API]') || line.includes('[BID]')) cls += ' log-api';
          html += `<span class="${cls}">${escapeHtml(line)}</span>`;
        }
      }
      term.innerHTML = html;
      if (autoScroll) term.scrollTop = term.scrollHeight;
    }

    function escapeHtml(str) {
      return str.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
    }

    async function poll() {
      try {
        const res = await fetch('/poll?offset=' + offset);
        if (!res.ok) throw new Error();
        const data = await res.json();
        dot.className = 'badge';
        document.getElementById('stat-ip').textContent = data.ip;
        document.getElementById('stat-heap').textContent = Math.round(data.heap / 1024) + ' KB';
        document.getElementById('stat-up').textContent = data.uptime + ' s';

        if (data.logs && data.logs.length > 0) {
          logsHistory.push(data.logs);
          if (logsHistory.length > 2000) logsHistory.shift();
          renderLogs();
        }
        offset = data.offset;
      } catch (e) {
        dot.className = 'badge offline';
      }
      setTimeout(poll, 250);
    }

    poll();
  </script>
</body>
</html>
)rawhtml";

// ─── Web Route Handlers ───────────────────────────────────────────────────────
static void handleRoot() {
    s_server.send_P(200, "text/html", PAGE_HTML);
}

static void handlePoll() {
    uint32_t clientOffset = 0;
    if (s_server.hasArg("offset")) {
        clientOffset = strtoul(s_server.arg("offset").c_str(), nullptr, 10);
    }

    uint32_t currentTotal = 0;
    uint32_t toCopy = 0;
    uint32_t startIdx = 0;

    portENTER_CRITICAL(&s_logMux);
    currentTotal = s_totalWritten;

    if (clientOffset == 0 && currentTotal > 0) {
        // Initial load: dump up to the most recent 4096 bytes
        toCopy = min((uint32_t)4096, currentTotal);
        startIdx = (s_head + WEB_LOG_BUFFER_SIZE - toCopy) % WEB_LOG_BUFFER_SIZE;
    } else if (clientOffset < currentTotal) {
        uint32_t available = currentTotal - clientOffset;
        if (available > WEB_LOG_BUFFER_SIZE) {
            available = WEB_LOG_BUFFER_SIZE;
        }
        toCopy = available;
        startIdx = (s_head + WEB_LOG_BUFFER_SIZE - toCopy) % WEB_LOG_BUFFER_SIZE;
    }

    for (uint32_t i = 0; i < toCopy; i++) {
        s_tempBuf[i] = s_buffer[(startIdx + i) % WEB_LOG_BUFFER_SIZE];
    }
    portEXIT_CRITICAL(&s_logMux);

    // Escape backslashes, quotes, and newlines for clean JSON serialization
    String escaped = "";
    escaped.reserve(toCopy + 128);
    for (size_t i = 0; i < toCopy; i++) {
        char c = s_tempBuf[i];
        if (c == '"') escaped += "\\\"";
        else if (c == '\\') escaped += "\\\\";
        else if (c == '\n') escaped += "\\n";
        else if (c == '\r') escaped += "\\r";
        else if (c == '\t') escaped += "\\t";
        else if ((uint8_t)c >= 32) escaped += c;
    }

    String json = "{";
    json += "\"offset\":" + String(currentTotal) + ",";
    json += "\"ip\":\"" + WiFi.localIP().toString() + "\",";
    json += "\"heap\":" + String(ESP.getFreeHeap()) + ",";
    json += "\"uptime\":" + String(millis() / 1000) + ",";
    json += "\"logs\":\"" + escaped + "\"";
    json += "}";

    s_server.send(200, "application/json", json);
}

// ─── Public API ───────────────────────────────────────────────────────────────
void WebLog_init() {
    if (s_serverStarted) return;

    s_server.on("/", HTTP_GET, handleRoot);
    s_server.on("/log", HTTP_GET, handleRoot);
    s_server.on("/poll", HTTP_GET, handlePoll);
    s_server.begin();
    s_serverStarted = true;
    Serial.printf("[WEBLOG] Web Serial server started on port %d! URL: http://%s:%d\n",
                  WEB_LOG_PORT, WiFi.localIP().toString().c_str(), WEB_LOG_PORT);
}

void WebLog_handle() {
    if (!s_serverStarted) {
        if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
            WebLog_init();
        }
        return;
    }
    s_server.handleClient();
}

static void webLogTask(void*) {
    while (true) {
        if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
            WebLog_handle();
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

bool WebLog_startTask() {
    if (s_taskHandle != nullptr) return true;
    BaseType_t res = xTaskCreatePinnedToCore(
        webLogTask,
        "WebLog_app",
        4096,
        nullptr,
        1,
        &s_taskHandle,
        0 // Core 0 with network tasks
    );
    return res == pdPASS;
}
