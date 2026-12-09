#ifndef BRIDGING_HEADER_H
#define BRIDGING_HEADER_H

#include <stdint.h>

typedef struct {
    int32_t success;
    double elapsed_ms;
    const char *output;
    const char *error_message;
} LuauRunResult;

LuauRunResult run_luau_script(const char *source_utf8, int32_t timeout_ms);
void free_luau_result(LuauRunResult result);

#endif
