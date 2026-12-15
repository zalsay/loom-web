#pragma once
#include "cJSON.h"

/* Strict UTF-8 JSON. Caller must cap transport bytes, reject literal NUL bytes,
 * then NUL-terminate s. Rejects duplicate keys, escaped NUL, excessive nesting
 * and node counts. Caller releases a successful result with cJSON_Delete(). */
cJSON *duck_port_parse_json(const char *s);
