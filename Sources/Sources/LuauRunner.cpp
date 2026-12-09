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

struct LuauSession {
    lua_State *L = nullptr;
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

void append_output(LuauSession *ctx, const std::string &text) {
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
    if (gc >= 0) return;
    auto *ctx = static_cast<LuauSession *>(lua_callbacks(L)->userdata);
    if (!ctx) return;
    if (now_ms() - ctx->start_ms >= ctx->max_time_ms) {
        ctx->timed_out = true;
        luaL_error(L, "Timeout: Vượt quá thời gian chạy tối đa (%d ms)", ctx->max_time_ms);
    }
}

int luau_print_impl(lua_State *L, const char *prefix) {
    auto *ctx = static_cast<LuauSession *>(lua_callbacks(L)->userdata);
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

int luau_custom_print(lua_State *L) { return luau_print_impl(L, nullptr); }
int luau_custom_warn(lua_State *L) { return luau_print_impl(L, "[WARN] "); }

int luau_tick(lua_State *L) {
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    double secs = static_cast<double>(tv.tv_sec) + static_cast<double>(tv.tv_usec) / 1e6;
    lua_pushnumber(L, secs);
    return 1;
}

const char *kRobloxGuiShim = R"LUAU(
local __nodesById = {}
local __nextId = 1
local VIEWPORT_W, VIEWPORT_H = 854, 480
local __lastMouseX, __lastMouseY = 427, 240

-- ===== Enum Proxy =====
local function makeEnumItem(enumName, itemName)
    return setmetatable({
        Name = itemName,
        EnumType = enumName,
        Value = 0,
    }, {
        __tostring = function() return itemName end,
        __eq = function(a, b)
            if type(b) == "string" then return a.Name == b end
            return type(b) == "table" and a.Name == b.Name and a.EnumType == b.EnumType
        end,
    })
end

Enum = setmetatable({}, {
    __index = function(self, enumName)
        local group = setmetatable({
            GetEnumItems = function() return {} end,
        }, {
            __index = function(g, itemName)
                local item = makeEnumItem(enumName, itemName)
                rawset(g, itemName, item)
                return item
            end,
            __tostring = function() return enumName end,
        })
        rawset(self, enumName, group)
        return group
    end,
})

-- ===== DataTypes =====
UDim = {}
local UDimMT = {
    __add = function(a, b) return UDim.new(a.Scale + b.Scale, a.Offset + b.Offset) end,
    __sub = function(a, b) return UDim.new(a.Scale - b.Scale, a.Offset - b.Offset) end,
    __eq = function(a, b) return type(b) == "table" and a.Scale == b.Scale and a.Offset == b.Offset end,
    __tostring = function(a) return string.format("{%g, %g}", a.Scale, a.Offset) end,
}
function UDim.new(scale, offset)
    return setmetatable({ Scale = scale or 0, Offset = offset or 0, __type = "UDim" }, UDimMT)
end

UDim2 = {}
local UDim2MT = {
    __add = function(a, b)
        return UDim2.new(a.X.Scale + b.X.Scale, a.X.Offset + b.X.Offset, a.Y.Scale + b.Y.Scale, a.Y.Offset + b.Y.Offset)
    end,
    __sub = function(a, b)
        return UDim2.new(a.X.Scale - b.X.Scale, a.X.Offset - b.X.Offset, a.Y.Scale - b.Y.Scale, a.Y.Offset - b.Y.Offset)
    end,
    __eq = function(a, b)
        return type(b) == "table" and a.__type == "UDim2" and b.__type == "UDim2"
            and a.X.Scale == b.X.Scale and a.X.Offset == b.X.Offset
            and a.Y.Scale == b.Y.Scale and a.Y.Offset == b.Y.Offset
    end,
    __index = {
        Lerp = function(self, goal, alpha)
            local a = alpha or 0
            return UDim2.new(
                self.X.Scale + (goal.X.Scale - self.X.Scale) * a,
                self.X.Offset + (goal.X.Offset - self.X.Offset) * a,
                self.Y.Scale + (goal.Y.Scale - self.Y.Scale) * a,
                self.Y.Offset + (goal.Y.Offset - self.Y.Offset) * a
            )
        end,
    },
    __tostring = function(a)
        return string.format("{%g, %g}, {%g, %g}", a.X.Scale, a.X.Offset, a.Y.Scale, a.Y.Offset)
    end,
}
function UDim2.new(a, b, c, d)
    if type(a) == "table" and a.__type == "UDim" then
        local y = (type(b) == "table" and b.__type == "UDim") and b or UDim.new(0, 0)
        return setmetatable({ X = a, Y = y, Width = a, Height = y, __type = "UDim2" }, UDim2MT)
    end
    local x = UDim.new(a or 0, b or 0)
    local y = UDim.new(c or 0, d or 0)
    return setmetatable({ X = x, Y = y, Width = x, Height = y, __type = "UDim2" }, UDim2MT)
end
function UDim2.fromScale(x, y) return UDim2.new(x or 0, 0, y or 0, 0) end
function UDim2.fromOffset(x, y) return UDim2.new(0, x or 0, 0, y or 0) end

Vector2 = {}
local Vector2MT
Vector2MT = {
    __add = function(a, b) return Vector2.new(a.X + b.X, a.Y + b.Y) end,
    __sub = function(a, b) return Vector2.new(a.X - b.X, a.Y - b.Y) end,
    __unm = function(a) return Vector2.new(-a.X, -a.Y) end,
    __mul = function(a, b)
        if type(a) == "number" then return Vector2.new(a * b.X, a * b.Y) end
        if type(b) == "number" then return Vector2.new(a.X * b, a.Y * b) end
        return Vector2.new(a.X * b.X, a.Y * b.Y)
    end,
    __div = function(a, b)
        if type(b) == "number" then return Vector2.new(a.X / b, a.Y / b) end
        return Vector2.new(a.X / b.X, a.Y / b.Y)
    end,
    __eq = function(a, b) return type(b) == "table" and a.X == b.X and a.Y == b.Y end,
    __index = {
        Lerp = function(self, goal, alpha)
            local a = alpha or 0
            return Vector2.new(self.X + (goal.X - self.X) * a, self.Y + (goal.Y - self.Y) * a)
        end,
        Dot = function(self, other) return self.X * other.X + self.Y * other.Y end,
    },
    __tostring = function(a) return string.format("%g, %g", a.X, a.Y) end,
}
function Vector2.new(x, y)
    local vx, vy = x or 0, y or 0
    return setmetatable({ X = vx, Y = vy, Magnitude = math.sqrt(vx * vx + vy * vy), __type = "Vector2" }, Vector2MT)
end
Vector2.zero = Vector2.new(0, 0)
Vector2.one = Vector2.new(1, 1)

Vector3 = {}
local Vector3MT
Vector3MT = {
    __add = function(a, b) return Vector3.new(a.X + b.X, a.Y + b.Y, a.Z + b.Z) end,
    __sub = function(a, b) return Vector3.new(a.X - b.X, a.Y - b.Y, a.Z - b.Z) end,
    __unm = function(a) return Vector3.new(-a.X, -a.Y, -a.Z) end,
    __mul = function(a, b)
        if type(a) == "number" then return Vector3.new(a * b.X, a * b.Y, a * b.Z) end
        if type(b) == "number" then return Vector3.new(a.X * b, a.Y * b, a.Z * b) end
        return Vector3.new(a.X * b.X, a.Y * b.Y, a.Z * b.Z)
    end,
    __div = function(a, b)
        if type(b) == "number" then return Vector3.new(a.X / b, a.Y / b, a.Z / b) end
        return Vector3.new(a.X / b.X, a.Y / b.Y, a.Z / b.Z)
    end,
    __eq = function(a, b) return type(b) == "table" and a.X == b.X and a.Y == b.Y and a.Z == b.Z end,
    __index = function(self, k)
        if k == "Unit" then
            local m = self.Magnitude
            if m > 0 then return Vector3.new(self.X / m, self.Y / m, self.Z / m) end
            return Vector3.new(0, 0, 0)
        elseif k == "Lerp" then
            return function(s, goal, alpha)
                local a = alpha or 0
                return Vector3.new(s.X + (goal.X - s.X) * a, s.Y + (goal.Y - s.Y) * a, s.Z + (goal.Z - s.Z) * a)
            end
        elseif k == "Dot" then
            return function(s, o) return s.X * o.X + s.Y * o.Y + s.Z * o.Z end
        end
        return nil
    end,
    __tostring = function(a) return string.format("%g, %g, %g", a.X, a.Y, a.Z) end,
}
function Vector3.new(x, y, z)
    local vx, vy, vz = x or 0, y or 0, z or 0
    return setmetatable({
        X = vx, Y = vy, Z = vz,
        Magnitude = math.sqrt(vx * vx + vy * vy + vz * vz),
        __type = "Vector3",
    }, Vector3MT)
end
Vector3.zero = Vector3.new(0, 0, 0)
Vector3.one = Vector3.new(1, 1, 1)

CFrame = {}
local CFrameMT = {
    __mul = function(a, b)
        if type(b) == "table" and b.__type == "Vector3" then
            return Vector3.new(a.X + b.X, a.Y + b.Y, a.Z + b.Z)
        end
        return CFrame.new((a.X or 0) + (b.X or 0), (a.Y or 0) + (b.Y or 0), (a.Z or 0) + (b.Z or 0))
    end,
}
function CFrame.new(x, y, z)
    if type(x) == "table" and x.__type == "Vector3" then
        return setmetatable({ X = x.X, Y = x.Y, Z = x.Z, Position = x, LookVector = Vector3.new(0, 0, -1), __type = "CFrame" }, CFrameMT)
    end
    local pos = Vector3.new(x or 0, y or 0, z or 0)
    return setmetatable({ X = pos.X, Y = pos.Y, Z = pos.Z, Position = pos, LookVector = Vector3.new(0, 0, -1), __type = "CFrame" }, CFrameMT)
end
function CFrame.Angles() return CFrame.new(0, 0, 0) end
function CFrame.lookAt(a) return CFrame.new(a) end
CFrame.identity = CFrame.new(0, 0, 0)

Color3 = {}
local Color3MT = {
    __eq = function(a, b) return type(b) == "table" and a.R == b.R and a.G == b.G and a.B == b.B end,
    __index = {
        Lerp = function(self, goal, alpha)
            local a = alpha or 0
            return Color3.new(
                self.R + (goal.R - self.R) * a,
                self.G + (goal.G - self.G) * a,
                self.B + (goal.B - self.B) * a
            )
        end,
        ToHex = function(self)
            return string.format("%02x%02x%02x", math.floor(self.R * 255 + 0.5), math.floor(self.G * 255 + 0.5), math.floor(self.B * 255 + 0.5))
        end,
        ToHSV = function(self)
            local r, g, b = self.R, self.G, self.B
            local mx, mn = math.max(r, g, b), math.min(r, g, b)
            local d = mx - mn
            local h = 0
            if d > 0 then
                if mx == r then h = ((g - b) / d) % 6
                elseif mx == g then h = (b - r) / d + 2
                else h = (r - g) / d + 4 end
                h = h / 6
            end
            local s = mx == 0 and 0 or d / mx
            return h, s, mx
        end,
    },
}
function Color3.new(r, g, b)
    return setmetatable({ R = r or 0, G = g or 0, B = b or 0, __type = "Color3" }, Color3MT)
end
function Color3.fromRGB(r, g, b)
    return Color3.new((r or 0) / 255, (g or 0) / 255, (b or 0) / 255)
end
function Color3.fromHex(hex)
    local h = tostring(hex or "000000"):gsub("^#", "")
    if #h == 3 then
        h = h:sub(1,1)..h:sub(1,1)..h:sub(2,2)..h:sub(2,2)..h:sub(3,3)..h:sub(3,3)
    end
    local r = tonumber(h:sub(1, 2), 16) or 0
    local g = tonumber(h:sub(3, 4), 16) or 0
    local b = tonumber(h:sub(5, 6), 16) or 0
    return Color3.fromRGB(r, g, b)
end
function Color3.fromHSV(h, s, v)
    h = (h or 0) % 1; s = s or 0; v = v or 0
    local i = math.floor(h * 6)
    local f = h * 6 - i
    local p, q, t = v * (1 - s), v * (1 - f * s), v * (1 - (1 - f) * s)
    local m = i % 6
    if m == 0 then return Color3.new(v, t, p)
    elseif m == 1 then return Color3.new(q, v, p)
    elseif m == 2 then return Color3.new(p, v, t)
    elseif m == 3 then return Color3.new(p, q, v)
    elseif m == 4 then return Color3.new(t, p, v)
    else return Color3.new(v, p, q) end
end

ColorSequenceKeypoint = {
    new = function(t, c) return { Time = t or 0, Value = c or Color3.new(1, 1, 1), __type = "ColorSequenceKeypoint" } end,
}
ColorSequence = {
    new = function(a, b)
        if type(a) == "table" and a.__type == "Color3" then
            local c2 = (type(b) == "table" and b.__type == "Color3") and b or a
            return { Keypoints = { ColorSequenceKeypoint.new(0, a), ColorSequenceKeypoint.new(1, c2) }, __type = "ColorSequence" }
        elseif type(a) == "table" then
            return { Keypoints = a, __type = "ColorSequence" }
        end
        return { Keypoints = { ColorSequenceKeypoint.new(0, Color3.new(1, 1, 1)), ColorSequenceKeypoint.new(1, Color3.new(1, 1, 1)) }, __type = "ColorSequence" }
    end,
}
NumberSequenceKeypoint = {
    new = function(t, v, env) return { Time = t or 0, Value = v or 0, Envelope = env or 0 } end,
}
NumberSequence = {
    new = function(a, b)
        if type(a) == "number" then
            return { Keypoints = { NumberSequenceKeypoint.new(0, a), NumberSequenceKeypoint.new(1, b or a) } }
        end
        return { Keypoints = a or {} }
    end,
}
NumberRange = { new = function(mn, mx) return { Min = mn or 0, Max = mx or mn or 0 } end }
TweenInfo = {
    new = function(t, style, dir, rep, rev, delay)
        return { Time = t or 0.25, EasingStyle = style, EasingDirection = dir, RepeatCount = rep or 0, Reverses = rev or false, DelayTime = delay or 0 }
    end,
}
Font = {
    new = function(family, weight, style)
        return { Family = tostring(family or ""), Weight = weight, Style = style, Name = tostring(family or "Gotham") }
    end,
    fromEnum = function(e) return { Name = tostring(e or "Gotham") } end,
    fromId = function(id) return { Name = "Gotham" } end,
    fromName = function(n) return { Name = tostring(n or "Gotham") } end,
}
Rect = { new = function(a, b, c, d) return { Min = Vector2.new(a, b), Max = Vector2.new(c, d) } end }
BrickColor = { new = function() return { Color = Color3.new(1, 1, 1), Name = "White" } end }

-- ===== Signal (RBXScriptSignal) =====
local function createSignal()
    local conns = {}
    local sig = {}
    function sig:Connect(fn)
        local c = { Connected = true, _fn = fn }
        function c:Disconnect()
            c.Connected = false
            for i, item in ipairs(conns) do
                if item == c then table.remove(conns, i) break end
            end
        end
        table.insert(conns, c)
        return c
    end
    sig.connect = sig.Connect
    function sig:Once(fn)
        local conn
        conn = sig:Connect(function(...)
            if conn then conn:Disconnect() end
            fn(...)
        end)
        return conn
    end
    function sig:Wait() return nil end
    function sig:_fire(...)
        local copy = {}
        for i, c in ipairs(conns) do copy[i] = c end
        for _, c in ipairs(copy) do
            if c.Connected and type(c._fn) == "function" then
                local ok, err = pcall(c._fn, ...)
                if not ok then
                    warn("[Callback] " .. tostring(err))
                end
            end
        end
    end
    function sig:_hasListeners()
        return #conns > 0
    end
    return sig
end

local function makeInputObject(inputType, state, posX, posY, deltaX, deltaY)
    local changedSig = createSignal()
    local propSigs = {}
    local obj = {
        UserInputType = inputType or Enum.UserInputType.MouseButton1,
        UserInputState = state or Enum.UserInputState.Begin,
        KeyCode = Enum.KeyCode.Unknown,
        Position = Vector3.new(posX or __lastMouseX, posY or __lastMouseY, 0),
        Delta = Vector3.new(deltaX or 0, deltaY or 0, 0),
        Changed = changedSig,
    }
    function obj:GetPropertyChangedSignal(prop)
        if not propSigs[prop] then propSigs[prop] = createSignal() end
        return propSigs[prop]
    end
    function obj:_setState(newState)
        obj.UserInputState = newState
        changedSig:_fire("UserInputState")
        if propSigs.UserInputState then propSigs.UserInputState:_fire() end
    end
    return obj
end

-- ===== Instance System =====
local DEFAULT_PROPS = {
    ScreenGui = { Enabled = true, DisplayOrder = 0, IgnoreGuiInset = false, ResetOnSpawn = true, ZIndexBehavior = Enum.ZIndexBehavior.Sibling },
    Frame = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = false, Rotation = 0, Active = false,
        Size = UDim2.new(0, 100, 0, 100), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53), AutomaticSize = Enum.AutomaticSize.None,
    },
    CanvasGroup = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = true, Rotation = 0, GroupTransparency = 0,
        Size = UDim2.new(0, 100, 0, 100), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53), AutomaticSize = Enum.AutomaticSize.None,
    },
    ScrollingFrame = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = true, Rotation = 0, Active = true,
        Size = UDim2.new(0, 200, 0, 200), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        CanvasSize = UDim2.new(0, 0, 2, 0), CanvasPosition = Vector2.new(0, 0), ScrollingDirection = Enum.ScrollingDirection.Y,
        AutomaticCanvasSize = Enum.AutomaticSize.None, AutomaticSize = Enum.AutomaticSize.None,
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53), ScrollBarThickness = 6,
    },
    TextLabel = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = false, Rotation = 0,
        Size = UDim2.new(0, 200, 0, 50), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53),
        Text = "Label", TextColor3 = Color3.fromRGB(27, 42, 53), TextTransparency = 0,
        TextSize = 14, TextScaled = false, TextWrapped = false, RichText = false,
        Font = Enum.Font.SourceSans, TextXAlignment = Enum.TextXAlignment.Center, TextYAlignment = Enum.TextYAlignment.Center,
        AutomaticSize = Enum.AutomaticSize.None,
    },
    TextButton = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = false, Rotation = 0, Active = true,
        Size = UDim2.new(0, 200, 0, 50), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(163, 162, 165), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53),
        Text = "Button", TextColor3 = Color3.fromRGB(27, 42, 53), TextTransparency = 0,
        TextSize = 14, TextScaled = false, TextWrapped = false, RichText = false, AutoButtonColor = true,
        Font = Enum.Font.SourceSans, TextXAlignment = Enum.TextXAlignment.Center, TextYAlignment = Enum.TextYAlignment.Center,
        AutomaticSize = Enum.AutomaticSize.None,
    },
    TextBox = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = false, Rotation = 0, Active = true,
        Size = UDim2.new(0, 200, 0, 40), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53),
        Text = "", PlaceholderText = "Nhập văn bản...", TextColor3 = Color3.fromRGB(27, 42, 53),
        PlaceholderColor3 = Color3.fromRGB(178, 178, 178), TextTransparency = 0,
        TextSize = 14, TextScaled = false, TextWrapped = false, RichText = false, ClearTextOnFocus = false,
        Font = Enum.Font.SourceSans, TextXAlignment = Enum.TextXAlignment.Left, TextYAlignment = Enum.TextYAlignment.Center,
        AutomaticSize = Enum.AutomaticSize.None,
    },
    ImageLabel = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = false, Rotation = 0,
        Size = UDim2.new(0, 100, 0, 100), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53),
        Image = "", ImageColor3 = Color3.fromRGB(255, 255, 255), ImageTransparency = 0,
        AutomaticSize = Enum.AutomaticSize.None,
    },
    ImageButton = {
        Visible = true, ZIndex = 1, LayoutOrder = 0, ClipsDescendants = false, Rotation = 0, Active = true,
        Size = UDim2.new(0, 100, 0, 100), Position = UDim2.new(0, 0, 0, 0), AnchorPoint = Vector2.new(0, 0),
        BackgroundColor3 = Color3.fromRGB(255, 255, 255), BackgroundTransparency = 0,
        BorderSizePixel = 0, BorderColor3 = Color3.fromRGB(27, 42, 53),
        Image = "", ImageColor3 = Color3.fromRGB(255, 255, 255), ImageTransparency = 0,
        AutomaticSize = Enum.AutomaticSize.None,
    },
    UICorner = { CornerRadius = UDim.new(0, 8) },
    UIStroke = { Color = Color3.fromRGB(0, 0, 0), Thickness = 1, Transparency = 0, Enabled = true, ApplyStrokeMode = Enum.ApplyStrokeMode.Contextual },
    UIPadding = {
        PaddingTop = UDim.new(0, 0), PaddingBottom = UDim.new(0, 0),
        PaddingLeft = UDim.new(0, 0), PaddingRight = UDim.new(0, 0),
    },
    UIGradient = { Color = ColorSequence.new(Color3.new(1, 1, 1)), Rotation = 0, Enabled = true, Offset = Vector2.new(0, 0) },
    UIListLayout = {
        FillDirection = Enum.FillDirection.Vertical, Padding = UDim.new(0, 0),
        HorizontalAlignment = Enum.HorizontalAlignment.Left, VerticalAlignment = Enum.VerticalAlignment.Top,
        SortOrder = Enum.SortOrder.LayoutOrder, Wraps = false,
    },
    UIGridLayout = {
        CellSize = UDim2.new(0, 100, 0, 100), CellPadding = UDim2.new(0, 5, 0, 5),
        HorizontalAlignment = Enum.HorizontalAlignment.Left, VerticalAlignment = Enum.VerticalAlignment.Top,
        SortOrder = Enum.SortOrder.LayoutOrder,
    },
    UIAspectRatioConstraint = { AspectRatio = 1 },
    UISizeConstraint = { MinSize = Vector2.new(0, 0), MaxSize = Vector2.new(1e5, 1e5) },
    UITextSizeConstraint = { MinTextSize = 1, MaxTextSize = 100 },
    UIScale = { Scale = 1 },
}

local function shallowCopyVal(v)
    if type(v) ~= "table" then return v end
    if v.__type == "UDim" then return UDim.new(v.Scale, v.Offset) end
    if v.__type == "UDim2" then return UDim2.new(v.X.Scale, v.X.Offset, v.Y.Scale, v.Y.Offset) end
    if v.__type == "Vector2" then return Vector2.new(v.X, v.Y) end
    if v.__type == "Vector3" then return Vector3.new(v.X, v.Y, v.Z) end
    if v.__type == "Color3" then return Color3.new(v.R, v.G, v.B) end
    return v
end

local function computeAbsoluteRect(inst, depth)
    if (depth or 0) > 24 then return 0, 0, VIEWPORT_W, VIEWPORT_H end
    local info = inst and inst.__internal
    if not info then return 0, 0, VIEWPORT_W, VIEWPORT_H end
    local cls = info.className
    if cls == "ScreenGui" or cls == "CoreGui" or cls == "PlayerGui" or cls == "StarterGui" or cls == "Folder" then
        return 0, 0, VIEWPORT_W, VIEWPORT_H
    end
    local parent = info.getParent()
    local px, py, pw, ph = 0, 0, VIEWPORT_W, VIEWPORT_H
    if parent then
        px, py, pw, ph = computeAbsoluteRect(parent, (depth or 0) + 1)
    end
    local p = info.props
    local s = p.Size
    local pos = p.Position
    local anc = p.AnchorPoint
    local w = (s and s.__type == "UDim2") and (pw * s.X.Scale + s.X.Offset) or 100
    local h = (s and s.__type == "UDim2") and (ph * s.Y.Scale + s.Y.Offset) or 100
    local x = px + ((pos and pos.__type == "UDim2") and (pw * pos.X.Scale + pos.X.Offset) or 0) - w * ((anc and anc.X) or 0)
    local y = py + ((pos and pos.__type == "UDim2") and (ph * pos.Y.Scale + pos.Y.Offset) or 0) - h * ((anc and anc.Y) or 0)
    return x, y, math.max(0, w), math.max(0, h)
end

Instance = {}
local createInstance

createInstance = function(className, parent)
    local id = __nextId
    __nextId += 1

    local props = { Name = className, ClassName = className }
    local defaults = DEFAULT_PROPS[className]
    if defaults then
        for k, v in pairs(defaults) do props[k] = shallowCopyVal(v) end
    end

    local children = {}
    local attributes = {}
    local parentRef = nil
    local signals = {
        MouseButton1Click = createSignal(),
        MouseButton1Down = createSignal(),
        MouseButton1Up = createSignal(),
        MouseButton2Click = createSignal(),
        MouseButton2Down = createSignal(),
        MouseButton2Up = createSignal(),
        Activated = createSignal(),
        MouseEnter = createSignal(),
        MouseLeave = createSignal(),
        MouseMoved = createSignal(),
        InputBegan = createSignal(),
        InputChanged = createSignal(),
        InputEnded = createSignal(),
        FocusLost = createSignal(),
        Focused = createSignal(),
        Changed = createSignal(),
        ChildAdded = createSignal(),
        ChildRemoved = createSignal(),
        DescendantAdded = createSignal(),
        DescendantRemoving = createSignal(),
        AncestryChanged = createSignal(),
        Destroying = createSignal(),
        SelectionGained = createSignal(),
        SelectionLost = createSignal(),
    }
    local propSignals = {}
    local attrSignals = {}

    local obj = {}
    local internal = {
        id = id,
        className = className,
        props = props,
        children = children,
        signals = signals,
        getParent = function() return parentRef end,
    }

    local methods = {}
    function methods:GetChildren()
        local list = {}
        for i, c in ipairs(children) do list[i] = c end
        return list
    end
    function methods:GetDescendants()
        local list = {}
        local function walk(arr)
            for _, c in ipairs(arr) do
                table.insert(list, c)
                walk(c:GetChildren())
            end
        end
        walk(children)
        return list
    end
    function methods:FindFirstChild(name, recursive)
        for _, c in ipairs(children) do
            if c.Name == name then return c end
        end
        if recursive then
            for _, c in ipairs(children) do
                local found = c:FindFirstChild(name, true)
                if found then return found end
            end
        end
        return nil
    end
    function methods:FindFirstChildOfClass(cls)
        for _, c in ipairs(children) do
            if c.ClassName == cls then return c end
        end
        return nil
    end
    function methods:FindFirstChildWhichIsA(cls, recursive)
        for _, c in ipairs(children) do
            if c:IsA(cls) then return c end
        end
        if recursive then
            for _, c in ipairs(children) do
                local found = c:FindFirstChildWhichIsA(cls, true)
                if found then return found end
            end
        end
        return nil
    end
    function methods:WaitForChild(name)
        return methods:FindFirstChild(name) or createInstance("Folder", obj)
    end
    function methods:IsA(cls)
        if cls == className or cls == "Instance" then return true end
        if cls == "GuiObject" or cls == "GuiBase2d" then
            return className == "Frame" or className == "ScrollingFrame" or className == "CanvasGroup"
                or className == "TextLabel" or className == "TextButton" or className == "TextBox"
                or className == "ImageLabel" or className == "ImageButton"
        end
        if cls == "GuiButton" then return className == "TextButton" or className == "ImageButton" end
        if cls == "UILayout" or cls == "UIGridStyleLayout" then return className == "UIListLayout" or className == "UIGridLayout" end
        return false
    end
    function methods:IsDescendantOf(ancestor)
        local cur = parentRef
        while cur do
            if cur == ancestor then return true end
            cur = cur.Parent
        end
        return false
    end
    function methods:GetFullName()
        return props.Name
    end
    function methods:GetAttribute(k) return attributes[k] end
    function methods:SetAttribute(k, v)
        attributes[k] = v
        if attrSignals[k] then attrSignals[k]:_fire() end
    end
    function methods:GetAttributes()
        local cp = {}
        for k, v in pairs(attributes) do cp[k] = v end
        return cp
    end
    function methods:GetAttributeChangedSignal(k)
        if not attrSignals[k] then attrSignals[k] = createSignal() end
        return attrSignals[k]
    end
    function methods:GetPropertyChangedSignal(propName)
        if not propSignals[propName] then propSignals[propName] = createSignal() end
        return propSignals[propName]
    end
    function methods:ClearAllChildren()
        while #children > 0 do
            children[#children]:Destroy()
        end
    end
    function methods:Destroy()
        signals.Destroying:_fire()
        obj.Parent = nil
        methods:ClearAllChildren()
        __nodesById[id] = nil
    end
    function methods:Clone()
        local copy = createInstance(className)
        for k, v in pairs(props) do
            if k ~= "ClassName" then copy[k] = shallowCopyVal(v) end
        end
        for _, c in ipairs(children) do
            local childCopy = c:Clone()
            childCopy.Parent = copy
        end
        return copy
    end
    function methods:TweenSize(endSize, _, _, _, _, cb)
        obj.Size = endSize
        if type(cb) == "function" then pcall(cb, Enum.TweenStatus.Completed) end
        return true
    end
    function methods:TweenPosition(endPos, _, _, _, _, cb)
        obj.Position = endPos
        if type(cb) == "function" then pcall(cb, Enum.TweenStatus.Completed) end
        return true
    end
    function methods:TweenSizeAndPosition(endSize, endPos, _, _, _, _, cb)
        obj.Size = endSize
        obj.Position = endPos
        if type(cb) == "function" then pcall(cb, Enum.TweenStatus.Completed) end
        return true
    end
    function methods:_detachChild(target)
        for i, c in ipairs(children) do
            if c == target then
                table.remove(children, i)
                signals.ChildRemoved:_fire(target)
                return
            end
        end
    end
    function methods:_attachChild(target)
        table.insert(children, target)
        signals.ChildAdded:_fire(target)
    end

    setmetatable(obj, {
        __index = function(_, k)
            if k == "__internal" then return internal end
            if k == "Parent" then return parentRef end
            if k == "AbsoluteSize" then
                local _, _, w, h = computeAbsoluteRect(obj, 0)
                return Vector2.new(w, h)
            end
            if k == "AbsolutePosition" then
                local x, y = computeAbsoluteRect(obj, 0)
                return Vector2.new(x, y)
            end
            if k == "TextBounds" then
                local txt = tostring(props.Text or "")
                local tsz = tonumber(props.TextSize) or 14
                return Vector2.new(#txt * tsz * 0.56, tsz * 1.25)
            end
            if k == "AbsoluteContentSize" then
                local totalW, totalH = 0, 0
                local p = parentRef
                if p and p.__internal then
                    local padOff = (props.Padding and props.Padding.Offset) or 0
                    local isHoriz = (tostring(props.FillDirection) == "Horizontal")
                    local count = 0
                    for _, c in ipairs(p.__internal.children) do
                        if c ~= obj and c:IsA("GuiObject") and c.Visible ~= false then
                            local _, _, cw, ch = computeAbsoluteRect(c, 0)
                            if isHoriz then
                                totalW += cw + (count > 0 and padOff or 0)
                                if ch > totalH then totalH = ch end
                            else
                                totalH += ch + (count > 0 and padOff or 0)
                                if cw > totalW then totalW = cw end
                            end
                            count += 1
                        end
                    end
                end
                return Vector2.new(totalW, totalH)
            end
            if methods[k] then return methods[k] end
            if signals[k] then return signals[k] end
            if props[k] ~= nil then return props[k] end
            for _, c in ipairs(children) do
                if c.Name == k then return c end
            end
            return nil
        end,
        __newindex = function(_, k, v)
            if k == "Parent" then
                if parentRef == v then return end
                if parentRef ~= nil and parentRef._detachChild then
                    parentRef:_detachChild(obj)
                end
                parentRef = v
                if v ~= nil and v._attachChild then
                    v:_attachChild(obj)
                end
                signals.Changed:_fire("Parent")
                signals.AncestryChanged:_fire(obj, v)
                if propSignals.Parent then propSignals.Parent:_fire() end
                return
            end
            if k == "FontFace" and type(v) == "table" and v.Name then
                props.Font = v.Name
            else
                props[k] = v
            end
            signals.Changed:_fire(k)
            if propSignals[k] then propSignals[k]:_fire() end
        end,
        __tostring = function() return props.Name end,
    })

    __nodesById[id] = obj
    if parent ~= nil then obj.Parent = parent end
    return obj
end

function Instance.new(className, parent)
    return createInstance(className, parent)
end

-- ===== Roblox Services =====
local CoreGui = createInstance("CoreGui")
CoreGui.Name = "CoreGui"
local PlayerGui = createInstance("PlayerGui")
PlayerGui.Name = "PlayerGui"
local StarterGui = createInstance("StarterGui")
StarterGui.Name = "StarterGui"
function StarterGui:SetCore() end
function StarterGui:SetCoreGuiEnabled() end

local LocalPlayer = createInstance("Player")
LocalPlayer.Name = "LocalPlayer"
LocalPlayer.DisplayName = "LocalPlayer"
LocalPlayer.UserId = 1000001
PlayerGui.Parent = LocalPlayer
function LocalPlayer:GetMouse()
    return {
        X = __lastMouseX,
        Y = __lastMouseY,
        Button1Down = createSignal(),
        Button1Up = createSignal(),
        Move = createSignal(),
        Idle = createSignal(),
    }
end

local PlayersService = createInstance("Players")
PlayersService.LocalPlayer = LocalPlayer
function PlayersService:GetPlayers() return { LocalPlayer } end

local TweenService = {
    Create = function(_, target, info, goals)
        local completed = createSignal()
        local tween = { Completed = completed, PlaybackState = Enum.PlaybackState.Begin }
        function tween:Play()
            if target and type(goals) == "table" then
                for k, v in pairs(goals) do
                    pcall(function() target[k] = v end)
                end
            end
            tween.PlaybackState = Enum.PlaybackState.Completed
            completed:_fire(Enum.PlaybackState.Completed)
        end
        function tween:Cancel() tween.PlaybackState = Enum.PlaybackState.Cancelled end
        function tween:Pause() tween.PlaybackState = Enum.PlaybackState.Paused end
        return tween
    end,
    GetValue = function(_, alpha) return alpha or 0 end,
}

local UserInputService = {
    TouchEnabled = true,
    MouseEnabled = true,
    KeyboardEnabled = false,
    InputBegan = createSignal(),
    InputEnded = createSignal(),
    InputChanged = createSignal(),
    WindowFocused = createSignal(),
    WindowFocusReleased = createSignal(),
    GetMouseLocation = function() return Vector2.new(__lastMouseX, __lastMouseY) end,
    GetLastInputType = function() return Enum.UserInputType.Touch end,
    IsKeyDown = function() return false end,
    IsMouseButtonPressed = function() return false end,
}

local RunService = {
    Heartbeat = createSignal(),
    RenderStepped = createSignal(),
    Stepped = createSignal(),
    IsClient = function() return true end,
    IsServer = function() return false end,
    IsStudio = function() return true end,
    BindToRenderStep = function() end,
    UnbindFromRenderStep = function() end,
}

local CurrentCamera = createInstance("Camera")
CurrentCamera.Name = "Camera"
CurrentCamera.ViewportSize = Vector2.new(VIEWPORT_W, VIEWPORT_H)
CurrentCamera.CFrame = CFrame.new(0, 0, 0)

local WorkspaceService = createInstance("Workspace")
WorkspaceService.CurrentCamera = CurrentCamera

local TextService = {
    GetTextSize = function(_, text, fontSize, _, frameSize)
        local s = tostring(text or "")
        local sz = tonumber(fontSize) or 14
        local maxW = (type(frameSize) == "table" and frameSize.X and frameSize.X > 0) and frameSize.X or 10000
        local rawW = #s * sz * 0.56
        if rawW <= maxW then
            return Vector2.new(rawW, sz * 1.25)
        end
        local lines = math.ceil(rawW / math.max(1, maxW))
        return Vector2.new(maxW, lines * sz * 1.25)
    end,
}

local GuiService = {
    GetGuiInset = function() return Vector2.new(0, 0), Vector2.new(0, 0) end,
    SelectedObject = nil,
}

local Services = {
    Players = PlayersService,
    CoreGui = CoreGui,
    StarterGui = StarterGui,
    TweenService = TweenService,
    UserInputService = UserInputService,
    RunService = RunService,
    TextService = TextService,
    GuiService = GuiService,
    Workspace = WorkspaceService,
    ReplicatedStorage = createInstance("ReplicatedStorage"),
    Lighting = createInstance("Lighting"),
    SoundService = createInstance("SoundService"),
    ContextActionService = { BindAction = function() end, UnbindAction = function() end },
    HttpService = {
        GenerateGUID = function() return "00000000-0000-4000-8000-000000000001" end,
        JSONEncode = function() return "{}" end,
        JSONDecode = function() return {} end,
    },
}

game = setmetatable({
    CoreGui = CoreGui,
    Players = PlayersService,
    StarterGui = StarterGui,
    Workspace = WorkspaceService,
    ReplicatedStorage = Services.ReplicatedStorage,
    PlaceId = 1,
    GameId = 1,
    IsLoaded = function() return true end,
    GetService = function(_, name)
        if not Services[name] then Services[name] = createInstance(name) end
        return Services[name]
    end,
    FindService = function(_, name) return Services[name] end,
}, {
    __index = function(_, k)
        if Services[k] then return Services[k] end
        return nil
    end,
})
Game = game
workspace = WorkspaceService
Workspace = WorkspaceService
script = createInstance("LocalScript")
gethui = function() return CoreGui end
cloneref = function(x) return x end
syn = { protect_gui = function() end }
setclipboard = function() end
identifyexecutor = function() return "Luau Studio iOS" end

task = {
    wait = function(t) return t or 0.016 end,
    spawn = function(fn, ...)
        if type(fn) == "function" then pcall(fn, ...) end
    end,
    defer = function(fn, ...)
        if type(fn) == "function" then pcall(fn, ...) end
    end,
    delay = function(_, fn, ...)
        if type(fn) == "function" then pcall(fn, ...) end
    end,
    cancel = function() end,
}
wait = task.wait
spawn = task.spawn
delay = task.delay

-- Đẩy nhịp RunService để các hiệu ứng spring/animation cập nhật vào trạng thái đích
function __STEP_RUNTIME(frames)
    local count = frames or 12
    local t0 = tick()
    for i = 1, count do
        if tick() - t0 > 0.12 then break end
        local dt = 1 / 30
        RunService.RenderStepped:_fire(dt)
        RunService.Heartbeat:_fire(dt)
        RunService.Stepped:_fire(i * dt, dt)
    end
end

-- ===== JSON Serializer =====
local function jsonEscape(str)
    local s = tostring(str or "")
    s = s:gsub("\\", "\\\\"):gsub('"', '\\"'):gsub("\n", "\\n"):gsub("\r", "\\r"):gsub("\t", "\\t")
    return '"' .. s .. '"'
end

local function safeNum(n, fallback)
    if type(n) ~= "number" or n ~= n or n == math.huge or n == -math.huge then
        return fallback or 0
    end
    return n
end

local function jsonColor(c, defR, defG, defB)
    if type(c) == "table" and c.__type == "Color3" then
        return string.format("[%.4f,%.4f,%.4f]", safeNum(c.R, defR), safeNum(c.G, defG), safeNum(c.B, defB))
    end
    return string.format("[%.4f,%.4f,%.4f]", defR, defG, defB)
end

local function jsonUDim2(u, sx, ox, sy, oy)
    if type(u) == "table" and u.__type == "UDim2" then
        return string.format("[%.4f,%.2f,%.4f,%.2f]", safeNum(u.X.Scale, 0), safeNum(u.X.Offset, 0), safeNum(u.Y.Scale, 0), safeNum(u.Y.Offset, 0))
    end
    return string.format("[%.4f,%.2f,%.4f,%.2f]", sx, ox, sy, oy)
end

local function jsonVec2(v)
    if type(v) == "table" and v.__type == "Vector2" then
        return string.format("[%.4f,%.4f]", safeNum(v.X, 0), safeNum(v.Y, 0))
    end
    return "[0,0]"
end

local function enumName(val, fallback)
    if type(val) == "table" and val.Name then return tostring(val.Name) end
    if type(val) == "string" then return val end
    return fallback
end

local VISUAL_CLASSES = {
    ScreenGui = true, Frame = true, ScrollingFrame = true, CanvasGroup = true,
    TextLabel = true, TextButton = true, TextBox = true, ImageLabel = true, ImageButton = true,
    Folder = true,
}

local function serializeNode(inst, depth)
    if depth > 28 then return nil end
    local info = inst.__internal
    if not info then return nil end
    local cls = info.className
    if not VISUAL_CLASSES[cls] then return nil end

    local p = info.props
    local cornerJson = "null"
    local strokeJson = "null"
    local paddingJson = "null"
    local gradientJson = "null"
    local listLayoutJson = "null"
    local gridLayoutJson = "null"
    local aspectRatioJson = "null"
    local uiScaleJson = "null"
    local visualChildren = {}

    for _, child in ipairs(info.children) do
        local ci = child.__internal
        if ci then
            local ccls = ci.className
            local cp = ci.props
            if ccls == "UICorner" then
                local r = cp.CornerRadius
                if type(r) == "table" and r.__type == "UDim" then
                    cornerJson = string.format("[%.4f,%.2f]", safeNum(r.Scale, 0), safeNum(r.Offset, 8))
                end
            elseif ccls == "UIStroke" and cp.Enabled ~= false then
                strokeJson = string.format(
                    '{"color":%s,"thickness":%.2f,"transparency":%.4f}',
                    jsonColor(cp.Color, 0, 0, 0),
                    safeNum(cp.Thickness, 1),
                    safeNum(cp.Transparency, 0)
                )
            elseif ccls == "UIPadding" then
                local pt, pb, pl, pr = cp.PaddingTop, cp.PaddingBottom, cp.PaddingLeft, cp.PaddingRight
                paddingJson = string.format(
                    "[%.4f,%.2f,%.4f,%.2f,%.4f,%.2f,%.4f,%.2f]",
                    pt and safeNum(pt.Scale, 0) or 0, pt and safeNum(pt.Offset, 0) or 0,
                    pb and safeNum(pb.Scale, 0) or 0, pb and safeNum(pb.Offset, 0) or 0,
                    pl and safeNum(pl.Scale, 0) or 0, pl and safeNum(pl.Offset, 0) or 0,
                    pr and safeNum(pr.Scale, 0) or 0, pr and safeNum(pr.Offset, 0) or 0
                )
            elseif ccls == "UIGradient" and cp.Enabled ~= false then
                local stops = {}
                if type(cp.Color) == "table" and type(cp.Color.Keypoints) == "table" then
                    for _, kp in ipairs(cp.Color.Keypoints) do
                        table.insert(stops, string.format('{"time":%.4f,"color":%s}', safeNum(kp.Time, 0), jsonColor(kp.Value, 1, 1, 1)))
                    end
                end
                if #stops > 0 then
                    gradientJson = string.format('{"rotation":%.2f,"stops":[%s]}', safeNum(cp.Rotation, 0), table.concat(stops, ","))
                end
            elseif ccls == "UIListLayout" then
                local pad = cp.Padding
                listLayoutJson = string.format(
                    '{"direction":%s,"padding":[%.4f,%.2f],"hAlign":%s,"vAlign":%s,"sortOrder":%s}',
                    jsonEscape(enumName(cp.FillDirection, "Vertical")),
                    pad and safeNum(pad.Scale, 0) or 0, pad and safeNum(pad.Offset, 0) or 0,
                    jsonEscape(enumName(cp.HorizontalAlignment, "Left")),
                    jsonEscape(enumName(cp.VerticalAlignment, "Top")),
                    jsonEscape(enumName(cp.SortOrder, "LayoutOrder"))
                )
            elseif ccls == "UIGridLayout" then
                gridLayoutJson = string.format(
                    '{"cellSize":%s,"cellPadding":%s,"hAlign":%s,"vAlign":%s,"sortOrder":%s}',
                    jsonUDim2(cp.CellSize, 0, 100, 0, 100),
                    jsonUDim2(cp.CellPadding, 0, 5, 0, 5),
                    jsonEscape(enumName(cp.HorizontalAlignment, "Left")),
                    jsonEscape(enumName(cp.VerticalAlignment, "Top")),
                    jsonEscape(enumName(cp.SortOrder, "LayoutOrder"))
                )
            elseif ccls == "UIAspectRatioConstraint" then
                aspectRatioJson = string.format("%.4f", safeNum(cp.AspectRatio, 1))
            elseif ccls == "UIScale" then
                uiScaleJson = string.format("%.4f", safeNum(cp.Scale, 1))
            elseif VISUAL_CLASSES[ccls] then
                local cj = serializeNode(child, depth + 1)
                if cj then table.insert(visualChildren, cj) end
            end
        end
    end

    local isVisible = (cls == "ScreenGui") and (p.Enabled ~= false) or (p.Visible ~= false)
    local isButton = (cls == "TextButton" or cls == "ImageButton")
    local hasExplicitClick = info.signals.MouseButton1Click:_hasListeners() or info.signals.Activated:_hasListeners()
    local isFullScreenOverlay = (type(p.Size) == "table" and p.Size.__type == "UDim2" and p.Size.X.Scale >= 0.95 and p.Size.Y.Scale >= 0.95 and safeNum(p.BackgroundTransparency, 0) >= 0.95)
    local isClickable = isButton or hasExplicitClick or (info.signals.InputBegan:_hasListeners() and not isFullScreenOverlay)

    local fields = {
        '"id":' .. tostring(info.id),
        '"className":' .. jsonEscape(cls),
        '"name":' .. jsonEscape(p.Name or cls),
        '"visible":' .. (isVisible and "true" or "false"),
        '"zIndex":' .. tostring(math.floor(safeNum(p.ZIndex, 1))),
        '"layoutOrder":' .. tostring(math.floor(safeNum(p.LayoutOrder, 0))),
        '"clipsDescendants":' .. (p.ClipsDescendants and "true" or "false"),
        '"rotation":' .. string.format("%.2f", safeNum(p.Rotation, 0)),
        '"size":' .. jsonUDim2(p.Size, 1, 0, 1, 0),
        '"position":' .. jsonUDim2(p.Position, 0, 0, 0, 0),
        '"anchorPoint":' .. jsonVec2(p.AnchorPoint),
        '"bgColor":' .. jsonColor(p.BackgroundColor3, 1, 1, 1),
        '"bgTransparency":' .. string.format("%.4f", safeNum(p.BackgroundTransparency, cls == "ScreenGui" and 1 or 0)),
        '"borderSize":' .. string.format("%.2f", safeNum(p.BorderSizePixel, 0)),
        '"borderColor":' .. jsonColor(p.BorderColor3, 0.1, 0.16, 0.2),
        '"text":' .. jsonEscape(p.Text or ""),
        '"placeholderText":' .. jsonEscape(p.PlaceholderText or ""),
        '"textColor":' .. jsonColor(p.TextColor3, 0.1, 0.16, 0.2),
        '"textTransparency":' .. string.format("%.4f", safeNum(p.TextTransparency, 0)),
        '"textSize":' .. string.format("%.2f", safeNum(p.TextSize, 14)),
        '"textScaled":' .. (p.TextScaled and "true" or "false"),
        '"textWrapped":' .. (p.TextWrapped and "true" or "false"),
        '"richText":' .. (p.RichText and "true" or "false"),
        '"font":' .. jsonEscape(enumName(p.Font, "SourceSans")),
        '"textXAlign":' .. jsonEscape(enumName(p.TextXAlignment, "Center")),
        '"textYAlign":' .. jsonEscape(enumName(p.TextYAlignment, "Center")),
        '"image":' .. jsonEscape(p.Image or ""),
        '"imageColor":' .. jsonColor(p.ImageColor3, 1, 1, 1),
        '"imageTransparency":' .. string.format("%.4f", safeNum(p.ImageTransparency, 0)),
        '"canvasSize":' .. jsonUDim2(p.CanvasSize, 0, 0, 2, 0),
        '"scrollingDirection":' .. jsonEscape(enumName(p.ScrollingDirection, "Y")),
        '"automaticSize":' .. jsonEscape(enumName(p.AutomaticSize, "None")),
        '"corner":' .. cornerJson,
        '"stroke":' .. strokeJson,
        '"padding":' .. paddingJson,
        '"gradient":' .. gradientJson,
        '"listLayout":' .. listLayoutJson,
        '"gridLayout":' .. gridLayoutJson,
        '"aspectRatio":' .. aspectRatioJson,
        '"uiScale":' .. uiScaleJson,
        '"clickable":' .. (isClickable and "true" or "false"),
        '"children":[' .. table.concat(visualChildren, ",") .. ']',
    }
    return "{" .. table.concat(fields, ",") .. "}"
end

function __COLLECT_ROOT_SCREENS()
    local roots = {}
    local seen = {}
    local function addFrom(container)
        for _, child in ipairs(container:GetChildren()) do
            local ci = child.__internal
            if ci and not seen[ci.id] and VISUAL_CLASSES[ci.className] then
                seen[ci.id] = true
                table.insert(roots, child)
            end
        end
    end
    addFrom(PlayerGui)
    addFrom(CoreGui)
    addFrom(StarterGui)
    if #roots == 0 then
        for _, inst in pairs(__nodesById) do
            local ci = inst.__internal
            if ci and ci.className == "ScreenGui" and ci.getParent() == nil and not seen[ci.id] then
                seen[ci.id] = true
                table.insert(roots, inst)
            end
        end
    end
    table.sort(roots, function(a, b)
        local da = a.__internal.props.DisplayOrder or 0
        local db = b.__internal.props.DisplayOrder or 0
        if da ~= db then return da < db end
        return a.__internal.id < b.__internal.id
    end)
    return roots
end

function __HAS_GUI()
    return #__COLLECT_ROOT_SCREENS() > 0
end

function __SERIALIZE_GUI_JSON()
    local roots = __COLLECT_ROOT_SCREENS()
    local arr = {}
    for _, r in ipairs(roots) do
        local j = serializeNode(r, 0)
        if j then table.insert(arr, j) end
    end
    return '{"screens":[' .. table.concat(arr, ",") .. ']}'
end

local function parseTapCoords(inst, argStr)
    local ax, ay, aw, ah = computeAbsoluteRect(inst, 0)
    local lx, ly = string.match(tostring(argStr or ""), "([%-%d%.]+),([%-%d%.]+)")
    local px = ax + (tonumber(lx) or (aw * 0.5))
    local py = ay + (tonumber(ly) or (ah * 0.5))
    __lastMouseX, __lastMouseY = px, py
    return px, py
end

function __FIRE_GUI_EVENT(nodeId, eventName, argStr)
    local inst = __nodesById[nodeId]
    if not inst or not inst.__internal then return end
    local sigs = inst.__internal.signals
    if eventName == "click" then
        local px, py = parseTapCoords(inst, argStr)
        local inp = makeInputObject(Enum.UserInputType.MouseButton1, Enum.UserInputState.Begin, px, py, 0, 0)
        sigs.MouseButton1Down:_fire(px, py)
        sigs.InputBegan:_fire(inp, false)
        UserInputService.InputBegan:_fire(inp, false)
        sigs.MouseButton1Click:_fire()
        sigs.Activated:_fire(inp, 1)
        inp:_setState(Enum.UserInputState.End)
        sigs.MouseButton1Up:_fire(px, py)
        sigs.InputEnded:_fire(inp, false)
        UserInputService.InputEnded:_fire(inp, false)
        __STEP_RUNTIME(16)
    elseif eventName == "text_changed" then
        inst.Text = argStr or ""
    elseif eventName == "focus_lost" then
        inst.Text = argStr or ""
        sigs.FocusLost:_fire(true)
        __STEP_RUNTIME(12)
    end
end
)LUAU";

bool load_and_call_chunk(lua_State *L, const char *code, const char *chunk_name, std::string &err_out) {
    size_t bcSize = 0;
    char *bc = luau_compile(code, std::strlen(code), nullptr, &bcSize);
    if (!bc) {
        err_out = "Không khởi tạo được trình biên dịch Luau.";
        return false;
    }
    int loadStatus = luau_load(L, chunk_name, bc, bcSize, 0);
    std::free(bc);
    if (loadStatus != 0) {
        const char *e = lua_tostring(L, -1);
        err_out = e ? std::string("[Lỗi cú pháp Luau] ") + e : "Lỗi biên dịch Luau.";
        lua_pop(L, 1);
        return false;
    }
    int runStatus = lua_pcall(L, 0, LUA_MULTRET, 0);
    if (runStatus != 0) {
        const char *e = lua_tostring(L, -1);
        err_out = e ? std::string("[Lỗi chạy] ") + e : "Lỗi thực thi Luau.";
        lua_pop(L, 1);
        return false;
    }
    return true;
}

} // namespace

extern "C" {

void *luau_session_create(const char *source_utf8, int32_t timeout_ms, LuauRunResult *out_res) {
    LuauRunResult res{0, 0, 0.0, nullptr, nullptr};
    if (!source_utf8) {
        res.error_message = dup_cstr("Mã nguồn trống.");
        if (out_res) *out_res = res;
        return nullptr;
    }

    auto *session = new LuauSession();
    session->start_ms = now_ms();
    session->max_time_ms = timeout_ms > 0 ? timeout_ms : 5000;

    lua_State *L = luaL_newstate();
    if (!L) {
        delete session;
        res.error_message = dup_cstr("Không khởi tạo được Luau VM.");
        if (out_res) *out_res = res;
        return nullptr;
    }
    session->L = L;

    luaL_openlibs(L);
    luaL_sandbox(L);
    luaL_sandboxthread(L);

    lua_pushcfunction(L, luau_custom_print, "print");
    lua_setglobal(L, "print");
    lua_pushcfunction(L, luau_custom_warn, "warn");
    lua_setglobal(L, "warn");
    lua_pushcfunction(L, luau_tick, "tick");
    lua_setglobal(L, "tick");

    lua_Callbacks *cb = lua_callbacks(L);
    cb->userdata = session;
    cb->interrupt = luau_interrupt;

    std::string shimErr;
    if (!load_and_call_chunk(L, kRobloxGuiShim, "@roblox_gui_shim", shimErr)) {
        res.elapsed_ms = static_cast<double>(now_ms() - session->start_ms);
        res.error_message = dup_cstr("Lỗi khởi tạo Roblox GUI Shim: " + shimErr);
        lua_close(L);
        delete session;
        if (out_res) *out_res = res;
        return nullptr;
    }

    session->start_ms = now_ms();
    int topBefore = lua_gettop(L);
    std::string userErr;
    bool ok = load_and_call_chunk(L, source_utf8, "@main.luau", userErr);
    res.elapsed_ms = static_cast<double>(now_ms() - session->start_ms);

    if (ok) {
        int retCount = lua_gettop(L) - topBefore;
        if (retCount > 0) {
            std::string retLine = "=> ";
            for (int i = topBefore + 1; i <= topBefore + retCount; i++) {
                size_t len = 0;
                const char *s = luaL_tolstring(L, i, &len);
                if (i > topBefore + 1) retLine.append(", ");
                if (s) retLine.append(s, len);
                lua_pop(L, 1);
            }
            retLine.push_back('\n');
            append_output(session, retLine);
        }
        lua_settop(L, topBefore);

        // Chạy vài nhịp RenderStepped/Heartbeat để GUI dùng spring mở ra đúng vị trí
        session->start_ms = now_ms();
        session->max_time_ms = 1000;
        lua_getglobal(L, "__STEP_RUNTIME");
        if (lua_isfunction(L, -1)) {
            lua_pushinteger(L, 18);
            lua_pcall(L, 1, 0, 0);
        }
        lua_settop(L, topBefore);

        res.success = 1;
        res.error_message = dup_cstr("");
    } else {
        lua_settop(L, topBefore);
        res.success = 0;
        res.error_message = dup_cstr(userErr);
    }

    lua_getglobal(L, "__HAS_GUI");
    if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0) {
        res.has_gui = lua_toboolean(L, -1) ? 1 : 0;
    }
    lua_settop(L, topBefore);

    res.output = dup_cstr(session->output);
    if (out_res) *out_res = res;
    return session;
}

const char *luau_session_get_gui_json(void *session_ptr) {
    auto *session = static_cast<LuauSession *>(session_ptr);
    if (!session || !session->L) return dup_cstr("{\"screens\":[]}");

    lua_State *L = session->L;
    session->start_ms = now_ms();
    session->max_time_ms = 3000;
    session->timed_out = false;
    int top = lua_gettop(L);

    lua_getglobal(L, "__SERIALIZE_GUI_JSON");
    if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0 && lua_isstring(L, -1)) {
        size_t len = 0;
        const char *str = lua_tolstring(L, -1, &len);
        std::string copy(str, len);
        lua_settop(L, top);
        return dup_cstr(copy);
    }
    lua_settop(L, top);
    return dup_cstr("{\"screens\":[]}");
}

LuauRunResult luau_session_fire_event(void *session_ptr, int32_t node_id, const char *event_name, const char *arg_utf8, int32_t timeout_ms) {
    LuauRunResult res{0, 0, 0.0, nullptr, nullptr};
    auto *session = static_cast<LuauSession *>(session_ptr);
    if (!session || !session->L) {
        res.error_message = dup_cstr("Phiên Luau chưa chạy.");
        return res;
    }

    lua_State *L = session->L;
    session->start_ms = now_ms();
    session->max_time_ms = timeout_ms > 0 ? timeout_ms : 3000;
    session->timed_out = false;
    session->output.clear();

    int top = lua_gettop(L);
    lua_getglobal(L, "__FIRE_GUI_EVENT");
    lua_pushinteger(L, node_id);
    lua_pushstring(L, event_name ? event_name : "click");
    lua_pushstring(L, arg_utf8 ? arg_utf8 : "");

    int status = lua_pcall(L, 3, 0, 0);
    res.elapsed_ms = static_cast<double>(now_ms() - session->start_ms);

    if (status == 0) {
        res.success = 1;
        res.error_message = dup_cstr("");
    } else {
        const char *e = lua_tostring(L, -1);
        res.success = 0;
        res.error_message = dup_cstr(e ? std::string("[Lỗi callback] ") + e : "Lỗi khi gọi sự kiện GUI.");
    }
    lua_settop(L, top);

    lua_getglobal(L, "__HAS_GUI");
    if (lua_isfunction(L, -1) && lua_pcall(L, 0, 1, 0) == 0) {
        res.has_gui = lua_toboolean(L, -1) ? 1 : 0;
    }
    lua_settop(L, top);

    res.output = dup_cstr(session->output);
    return res;
}

void luau_session_destroy(void *session_ptr) {
    auto *session = static_cast<LuauSession *>(session_ptr);
    if (!session) return;
    if (session->L) lua_close(session->L);
    delete session;
}

void free_luau_cstr(const char *ptr) {
    if (ptr) std::free(const_cast<char *>(ptr));
}

void free_luau_result(LuauRunResult result) {
    if (result.output) std::free(const_cast<char *>(result.output));
    if (result.error_message) std::free(const_cast<char *>(result.error_message));
}

} // extern "C"
