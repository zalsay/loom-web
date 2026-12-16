#pragma once

#include "esp_err.h"

/* Start a local diagnostic task. Its only output is a serial log. */
esp_err_t dog_wake_start(void);
