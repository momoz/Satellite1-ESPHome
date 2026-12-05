# Vendored ESPHome `sendspin` (from ESPHome 2026.12.0b1)

Copied unchanged from the ESPHome 2026.12.0b1 wheel except one line in `sendspin_hub.cpp`
(`config.httpd_ctrl_port = 32773;`, marked `OLSEN:`). Reason: the Satellite1 web UI's web_server on port 80
holds the ESP-IDF default httpd control port 32768, so Sendspin (Music Assistant playback) could not start.
On every ESPHome bump: re-copy the component from the new wheel and re-apply that line, or drop this
override once ESPHome exposes the control port.
