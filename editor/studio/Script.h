#pragma once
extern "C" {
#include "third_party/lua/lauxlib.h"
#include "third_party/lua/lua.h"
#include "third_party/lua/lualib.h"
}
#include <cstdlib>
#include <unordered_map>

#include "Scene.h"

class Script {
    lua_State* vm = nullptr;
    size_t bytes = 0;
    Model* scene = nullptr;
    std::unordered_map<std::string, size_t> indices;
    static void* allocate(void* context, void* ptr, size_t old, size_t size) {
        auto& used = static_cast<Script*>(context)->bytes;
        if (!ptr)
            old = 0;
        if (!size) {
            used -= old;
            std::free(ptr);
            return nullptr;
        }
        if (size > 4 * 1024 * 1024 - (used - old))
            return nullptr;
        auto next = std::realloc(ptr, size);
        if (next)
            used = used - old + size;
        return next;
    }
    struct Override {
        size_t i;
        DirectX::XMFLOAT3 offset, rotation;
        float gain;
    };
    std::vector<Override> restore;
    static int edit(lua_State* L) {
        auto self = static_cast<Script*>(lua_touserdata(L, lua_upvalueindex(1)));
        auto key = luaL_checkstring(L, 1);
        auto it = self->indices.find(key);
        if (it == self->indices.end())
            return luaL_error(L, "Unknown part: %s", key);
        auto& part = self->scene->parts[it->second];
        if (self->restore.size() >= 2048)
            return luaL_error(L, "Too many edits");
        self->restore.push_back({it->second, part.offset, part.rotation, part.emissionGain});
        auto n = [](lua_State* state, int i) {
            double x = luaL_checknumber(state, i);
            if (!std::isfinite(x) || fabs(x) > 100000)
                luaL_error(state, "Value outside script limits");
            return float(x);
        };
        int op = int(lua_tointeger(L, lua_upvalueindex(2)));
        if (op == 2)
            part.emissionGain = std::clamp(n(L, 2), 0.f, 12.f);
        else
            (op ? part.rotation : part.offset) = {n(L, 2), n(L, 3), n(L, 4)};
        return 0;
    }
    bool result(int status) {
        if (!status)
            return true;
        auto text = lua_tostring(vm, -1);
        error = text ? text : "Lua error";
        stop();
        return false;
    }

public:
    char code[8192]{};
    std::string error;
    double elapsed = 0;
    ~Script() { stop(); }
    bool running() const { return vm != nullptr; }
    void resetPose() {
        while (!restore.empty()) {
            auto v = restore.back();
            restore.pop_back();
            auto& part = scene->parts[v.i];
            part.offset = v.offset;
            part.rotation = v.rotation;
            part.emissionGain = v.gain;
        }
    }
    void stop() {
        resetPose();
        if (vm)
            lua_close(vm);
        vm = nullptr;
        indices.clear();
    }
    bool start(Model& model) {
        stop();
        restore.reserve(2048);
        scene = &model;
        elapsed = 0;
        error.clear();
        vm = lua_newstate(allocate, this);
        if (!vm) {
            error = "Cannot allocate Lua VM";
            return false;
        }
        luaL_requiref(vm, "math", luaopen_math, 1);
        lua_pop(vm, 1);
        for (size_t i = 0; i < model.parts.size(); i++)
            indices.emplace(model.parts[i].name, i);
        int op = 0;
        for (auto name : {"move", "rotate", "glow"}) {
            lua_pushlightuserdata(vm, this);
            lua_pushinteger(vm, op++);
            lua_pushcclosure(vm, edit, 2);
            lua_setglobal(vm, name);
        }
        lua_sethook(
            vm, [](lua_State* L, lua_Debug*) { luaL_error(L, "Instruction budget exceeded"); }, LUA_MASKCOUNT, 50000);
        if (!result(luaL_loadbufferx(vm, code, strlen(code), "Studio", "t")) || !result(lua_pcall(vm, 0, 0, 0)))
            return false;
        resetPose();
        lua_getglobal(vm, "update");
        if (!lua_isfunction(vm, -1)) {
            error = "Define function update(t, dt)";
            stop();
            return false;
        }
        return true;
    }
    void tick(float dt) {
        if (!vm)
            return;
        resetPose();
        lua_sethook(vm, lua_gethook(vm), LUA_MASKCOUNT, 50000);
        elapsed += dt;
        lua_pushvalue(vm, 1);
        lua_pushnumber(vm, elapsed);
        lua_pushnumber(vm, dt);
        result(lua_pcall(vm, 2, 0, 0));
    }
};
