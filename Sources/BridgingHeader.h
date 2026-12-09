#ifndef BRIDGING_HEADER_H
#define BRIDGING_HEADER_H

#include <stdint.h>

typedef struct {
    int32_t success;
    int32_t has_gui;
    double elapsed_ms;
    const char *output;
    const char *error_message;
} LuauRunResult;

void *luau_session_create(const char *source_utf8, int32_t timeout_ms, LuauRunResult *out_res);
const char *luau_session_get_gui_json(void *session);
LuauRunResult luau_session_fire_event(void *session, int32_t node_id, const char *event_name, const char *arg_utf8, int32_t timeout_ms);
void luau_session_destroy(void *session);
void free_luau_cstr(const char *ptr);
void free_luau_result(LuauRunResult result);

#endif
