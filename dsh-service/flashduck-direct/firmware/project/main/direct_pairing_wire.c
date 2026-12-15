#include "direct_pairing_wire.h"
#include "duck_board_key.h"
#include "cJSON.h"
#include <string.h>

void direct_pairing_request_body(const unsigned char *key,
                                 char out[DIRECT_PAIRING_REQUEST_LEN + 1])
{
    static const char prefix[] = "{\"device_key\":\"", suffix[] = "\"}";
    _Static_assert(sizeof(prefix) - 1 + DUCK_BOARD_KEY_HEX_LEN + sizeof(suffix) ==
                   DIRECT_PAIRING_REQUEST_LEN + 1, "pairing JSON layout changed");
    memcpy(out, prefix, sizeof(prefix) - 1);
    duck_board_key_encode(key, out + sizeof(prefix) - 1);
    memcpy(out + sizeof(prefix) - 1 + DUCK_BOARD_KEY_HEX_LEN, suffix, sizeof(suffix));
}

bool direct_pairing_parse(const char *json, size_t len, direct_pairing_reply_t *out)
{
    if (!json || !out || !len || len > DIRECT_PAIRING_REPLY_LIMIT || memchr(json, 0, len)) return false;
    char buf[DIRECT_PAIRING_REPLY_LIMIT + 1];
    memcpy(buf, json, len);
    buf[len] = '\0';
    /* Only an ASCII envelope is valid; escaping is unnecessary and could hide NULs. */
    for (size_t i = 0; i < len; ++i)
        if (buf[i] == '\\' || (unsigned char)buf[i] >= 127 ||
            (buf[i] < ' ' && buf[i] != '\r' && buf[i] != '\n' && buf[i] != '\t')) return false;
    /* Expect at most two object levels (no arrays). Do not pass oversized trees
     * to recursive cJSON on this small task stack. No value contains braces. */
    unsigned opens = 0;
    for (size_t i = 0; i < len; ++i)
        if (buf[i] == '[' || (buf[i] == '{' && ++opens > 2)) return false;
    const char *end = NULL;
    cJSON *root = cJSON_ParseWithLengthOpts(buf, len + 1, &end, 1);
    const cJSON *data = cJSON_GetObjectItemCaseSensitive(root, "data");
    const char *state = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, "state"));
    direct_pairing_reply_t v = {0};
    bool valid = false;
    if (!cJSON_IsObject(root) || root->child != data || !cJSON_IsObject(data) || data->next || !state) goto done;
    int fields = cJSON_GetArraySize(data);
    if (fields == 1 && (!strcmp(state, "unbound") || !strcmp(state, "bound"))) {
        v.state = state[0] == 'b' ? PAIR_WIRE_BOUND : PAIR_WIRE_UNBOUND;
        valid = true;
    } else if (fields == 3 && !strcmp(state, "pending")) {
        const char *code = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(data, "code"));
        const cJSON *ttl = cJSON_GetObjectItemCaseSensitive(data, "expires_in");
        if (!direct_pairing_code_valid(code) || !cJSON_IsNumber(ttl) || ttl->valuedouble != ttl->valueint ||
            ttl->valueint < 1 || ttl->valueint > DIRECT_PAIRING_TTL_S) goto done;
        v.state = PAIR_WIRE_PENDING;
        v.expires_in = ttl->valueint;
        memcpy(v.code, code, sizeof(v.code));
        valid = true;
    }
    if (valid) *out = v;
done:
    cJSON_Delete(root);
    return valid;
}
