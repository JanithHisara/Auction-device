# HTTPS trust assets

`auction_root_ca.pem` contains the public ISRG Root X1 and ISRG Root X2 trust
anchors for the deployed server. PlatformIO embeds them as null-terminated
PEM with `board_build.embed_txtfiles`. The entire PEM is parsed into the ESP-TLS
global CA store before networking and display tasks start. The WebSocket client
uses this store and checks the server hostname. An empty or invalid store stops
initialization. No private keys are stored here.

The device waits for Wi-Fi and a fresh SNTP response during each boot before
establishing TLS. A plausible RTC date retained after a watchdog reset is not
sufficient. Unanswered time requests retry after 30 seconds. The clock is
refreshed once after a failed connection attempt, and the UTC date used for TLS
is logged. Three NTP servers provide fallback if one is unavailable.

WebSocket socket I/O uses 1 KiB chunks, which are assembled into the existing
8 KiB message buffer. This saves 14 KiB across the client's receive/transmit
buffers without reducing the message limit.

IDF 4.4's WebSocket event API does not expose TLS verification flags. The
`--wrap=esp_transport_connect` linker hook reports `[WS][TLS]` details from the
actual failed socket, including certificate flags, free heap, largest block and
stack watermark. It preserves the original connection result and error state.
No extra diagnostic connection is opened. Certificate and hostname verification
remain enabled throughout.

Rebuild and upload after replacing this root certificate if the server changes
certificate authorities. Renewing a server certificate under the same trusted
root does not normally require a firmware update.

`x509_crt_bundle.bin` is the previous Arduino-format trust bundle retained as a
project asset. The persistent WebSocket transport uses the PEM asset above.
