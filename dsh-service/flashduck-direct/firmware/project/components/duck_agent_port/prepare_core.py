"""Generate the local adaptation of the pinned CC BY-NC-SA 4.0 DuckClaw loop.

Preserve the board-side message/context/session/ReAct/tool/response loop. Omit
all automatic body motion, LCD typewriter, relation writes and watchdog changes;
notify the application when its PSRAM scratch buffers are really allocated.
The original is kept byte-for-byte in upstream; never edit it in-place.
"""
import hashlib
import sys
from pathlib import Path

source, output = map(Path, sys.argv[1:])
raw = source.read_bytes()
if hashlib.sha256(raw).hexdigest() != '200c46e535a99a8b0e64d40cb1014748938dbaad3f21537092373a14f10daee8':
    raise SystemExit('Refusing unreviewed DuckClaw agent loop')
s = raw.decode()

def omit(begin, end):
    global s
    a = s.index(begin)
    s = s[:a] + s[s.index(end, a):]

s = s.replace('#include "agent_loop.h"', '#include "agent/agent_loop.h"\n#include "duck_port.h"')
omit('#include "lcd/lcd_display.h"', '#include <string.h>')
omit('static bool text_contains_any', '/* Build the assistant')
omit('    /* Unsubscribe this task', '    /* Allocate large buffers')
s = s.replace('        vTaskDelete(NULL);', '        free(system_prompt); free(history_json); free(tool_output);\n        duck_port_core_online(false);\n        vTaskDelete(NULL);', 1)
s = s.replace('    while (1) {', '    duck_port_core_online(true);\n    while (1) {', 1)
omit('        /* 0. Increment relation', '        /* 1. Build system')
omit('        lcd_set_state(LCD_STATE_THINKING);', '        /* 4. ReAct loop')
omit('        lcd_state_t chat_mood', '        int iteration')
omit('            chat_mood = choose_', '            /* Save assistant reply')
omit('            lcd_set_state(LCD_STATE_SPEAKING);', '            /* Push response')
omit('            lcd_set_state(LCD_STATE_ERROR);', '            duckclaw_msg_t out = ')
omit('        vTaskDelay(pdMS_TO_TICKS(3000));', '        /* Log memory status')
s = s.replace('message_bus_push_outbound(&out);', 'if (message_bus_push_outbound(&out) != ESP_OK) free(out.content);')
# Never pass absent/partial JSON through to an LLM if input allocation fails.
s = s.replace('        /* Save user message NOW', '        bool request_ok = messages && user_msg && cJSON_IsString(cJSON_GetObjectItemCaseSensitive(user_msg,"content"));\n        /* Save user message NOW')
s = s.replace('while (iteration < DUCKCLAW_AGENT_MAX_TOOL_ITER)', 'while (request_ok && iteration < DUCKCLAW_AGENT_MAX_TOOL_ITER)')
output.parent.mkdir(parents=True, exist_ok=True)
if not output.exists() or output.read_text() != s:
    output.write_text(s)
