#include "lua.h"
#include "lualib.h"
#include "luacode.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <sys/time.h>

extern "C" {
#include "BridgingHeader.h"
}

namespace {

constexpr size_t kMaxOutputBytes = 512 * 1024;

struct LuauRunContext {
    int64_t start_ms = 0;
    int32_t max_time_ms = 5000;
    bool timed_out = false;
    std::string output;
};

int64_t now_ms() {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return static_cast<int64_t>(tv.tv_sec) * 1000LL + static_cast<int64_t>(tv.tv_usec / 1000);
}

char *dup_cstr(const std::string &s) {
    char *buf = static_cast<char *>(std::malloc(s.size() + 1));
    if (!buf) return nullptr;
    std::memcpy(buf, s.data(), s.size());
    buf[s.size()] = '\0';
    return buf;
}

void append_output(LuauRunContext *ctx, const std::string &text) {
    if (!ctx || ctx->output.size() >= kMaxOutputBytes) return;
    size_t remain = kMaxOutputBytes - ctx->output.size();
    if (text.size() <= remain) {
        ctx->output.append(text);
    } else {
        ctx->output.append(text.data(), remain);
        ctx->output.append("\n... [Output quá 512KB đã tự cắt bớt]\n");
    }
}

void luau_interrupt(lua_State *L, int gc) {
    if (gc >= 0) return; // Không ngắt khi GC đang chạy
    auto *ctx = static_cast<LuauRunContext *>(lua_callbacks(L)->userdata);
    if (!ctx) return;
    if (now_ms() - ctx->start_ms >= ctx->max_time_ms) {
        ctx->timed_out = true;
        luaL_error(L, "Timeout: Vượt quá thời gian chạy tối đa (%d ms)", ctx->max_time_ms);
    }
}

int luau_print_impl(lua_State *L, const char *prefix) {
    auto *ctx = static_cast<LuauRunContext *>(lua_callbacks(L)->userdata);
    int n = lua_gettop(L);
    std::string line;
    if (prefix) line.append(prefix);
    for (int i = 1; i <= n; i++) {
        size_t len = 0;
        const char *s = luaL_tolstring(L, i, &len);
        if (i > 1) line.push_back('\t');
        if (s) line.append(s, len);
        lua_pop(L, 1);
    }
    line.push_back('\n');
    append_output(ctx, line);
    return 0;
}

int luau_custom_print(lua_State *L) {
    return luau_print_impl(L, nullptr);
}

int luau_custom_warn(lua_State *L) {
    return luau_print_impl(L, "[WARN] ");
}

int luau_tick(lua_State *L) {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    double secs = static_cast<double>(tv.tv_sec) + static_cast<double>(tv.tv_usec) / 1e6;
    lua_pushnumber(L, secs);
    return 1;
}

} // namespace

extern "C" {

LuauRunResult run_luau_script(const char *source_utf8, int32_t timeout_ms) {
    LuauRunResult res{0, 0.0, nullptr, nullptr};
    if (!source_utf8) {
        res.error_message = dup_cstr("Mã nguồn trống.");
        return res;
    }

    LuauRunContext ctx;
    ctx.start_ms = now_ms();
    ctx.max_time_ms = timeout_ms > 0 ? timeout_ms : 5000;

    // 1. Biên dịch mã nguồn Luau sang bytecode chuẩn
    size_t bytecodeSize = 0;
    char *bytecode = luau_compile(source_utf8, std::strlen(source_utf8), nullptr, &bytecodeSize);
    if (!bytecode) {
        res.elapsed_ms = static_cast<double>(now_ms() - ctx.start_ms);
        res.error_message = dup_cstr("Không khởi tạo được bộ nhớ trình biên dịch Luau.");
        return res;
    }

    // 2. Tạo máy ảo Luau và mở đủ thư viện chuẩn (buffer, bit32, utf8, math, string, table, os, vector...)
    lua_State *L = luaL_newstate();
    if (!L) {
        std::free(bytecode);
        res.elapsed_ms = static_cast<double>(now_ms() - ctx.start_ms);
        res.error_message = dup_cstr("Không khởi tạo được Luau VM.");
        return res;
    }

    luaL_openlibs(L);

    lua_pushcfunction(L, luau_custom_print, "print");
    lua_setglobal(L, "print");

    lua_pushcfunction(L, luau_custom_warn, "warn");
    lua_setglobal(L, "warn");

    lua_pushcfunction(L, luau_tick, "tick");
    lua_setglobal(L, "tick");

    // Bật chế độ sandbox an toàn của Luau
    luaL_sandbox(L);
    luaL_sandboxthread(L);

    lua_Callbacks *cb = lua_callbacks(L);
    cb->userdata = &ctx;
    cb->interrupt = luau_interrupt;

    // 3. Nạp bytecode và chạy
    int loadStatus = luau_load(L, "@main.luau", bytecode, bytecodeSize, 0);
    std::free(bytecode);

    if (loadStatus != 0) {
        const char *err = lua_tostring(L, -1);
        res.success = 0;
        res.elapsed_ms = static_cast<double>(now_ms() - ctx.start_ms);
        res.output = dup_cstr(ctx.output);
        res.error_message = dup_cstr(err ? std::string("[Lỗi cú pháp Luau] ") + err : "Lỗi biên dịch Luau.");
        lua_close(L);
        return res;
    }

    int runStatus = lua_pcall(L, 0, LUA_MULTRET, 0);
    res.elapsed_ms = static_cast<double>(now_ms() - ctx.start_ms);

    if (runStatus == 0) {
        int retCount = lua_gettop(L);
        if (retCount > 0) {
            std::string retLine = "=> ";
            for (int i = 1; i <= retCount; i++) {
                size_t len = 0;
                const char *s = luaL_tolstring(L, i, &len);
                if (i > 1) retLine.append(", ");
                if (s) retLine.append(s, len);
                lua_pop(L, 1);
            }
            retLine.push_back('\n');
            append_output(&ctx, retLine);
        }
        res.success = 1;
        res.output = dup_cstr(ctx.output);
        res.error_message = dup_cstr("");
    } else {
        const char *err = lua_tostring(L, -1);
        res.success = 0;
        res.output = dup_cstr(ctx.output);
        res.error_message = dup_cstr(err ? std::string("[Lỗi chạy] ") + err : "Lỗi không xác định khi thực thi.");
    }

    lua_close(L);
    return res;
}

void free_luau_result(LuauRunResult result) {
    if (result.output) std::free(const_cast<char *>(result.output));
    if (result.error_message) std::free(const_cast<char *>(result.error_message));
}

} // extern "C"
