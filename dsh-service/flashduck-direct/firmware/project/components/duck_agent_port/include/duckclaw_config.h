#pragma once
/* Port-local limits. No upstream build-time secrets or action/portal configuration. */
#define DUCKCLAW_AGENT_STACK (12 * 1024)
#define DUCKCLAW_AGENT_PRIO 3
#define DUCKCLAW_AGENT_CORE 0
#define DUCKCLAW_AGENT_MAX_HISTORY 6
#define DUCKCLAW_AGENT_MAX_TOOL_ITER 3
#define DUCKCLAW_MAX_TOOL_CALLS 1
#define DUCKCLAW_LLM_STREAM_BUF_SIZE (16 * 1024)
#define DUCKCLAW_CONTEXT_BUF_SIZE 1024
#define DUCKCLAW_BUS_QUEUE_LEN 1
