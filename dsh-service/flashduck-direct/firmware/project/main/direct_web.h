#ifndef FLASHDUCK_DIRECT_WEB_H
#define FLASHDUCK_DIRECT_WEB_H

#include "esp_err.h"

/* Start once from the application task, after NVS, esp_netif and the default
 * event loop are ready, and before any other code initializes Wi-Fi. Owns an
 * AP-only interface at http://192.168.4.1/. The caller supplies a unique WPA2
 * password; no credentials are logged or stored by this module. */
esp_err_t direct_web_start(const char *ssid, const char *password);

#endif
