/*
 *  resa-multiplayer (resam)
 *  Resource Implementation
 */

#include "resource.hpp"
#include "resource_manager.hpp"
#include "event_manager.hpp"
#include "bindings.hpp"
#include "mysql_bridge.hpp"
#include <ghc/filesystem.hpp>
#include <toml.hpp>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>

namespace Resa {

namespace fs = ghc::filesystem;

Resource::Resource(const std::string& name, const std::string& path, ResourceManager* manager)
    : manager_(manager) {
    meta_.name = name;
    meta_.path = path;
}

Resource::~Resource() {
    Stop();
}

namespace {
CompressionMethod ParseCompressionName(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (lower == "lz4") return CompressionMethod::LZ4;
    if (lower == "zstd") return CompressionMethod::Zstd;
    if (lower == "gzip") return CompressionMethod::Gzip;
    return CompressionMethod::None;
}

void ReadTomlStringArray(const toml::node* node, std::vector<std::string>& out) {
    if (!node) return;
    if (auto arr = node->as_array()) {
        for (const auto& elem : *arr) {
            if (auto val = elem.value<std::string>()) {
                out.push_back(*val);
            }
        }
    } else if (auto val = node->value<std::string>()) {
        out.push_back(*val);
    }
}
} // namespace

bool Resource::LoadManifest() {
    // Reset manifest fields so they don't duplicate on restart/refresh
    meta_.serverScripts.clear();
    meta_.sharedScripts.clear();
    meta_.clientScripts.clear();
    meta_.assetFiles.clear();
    meta_.assetCompression.clear();
    meta_.assetCompressionLevel = -1;
    meta_.models.clear();
    meta_.animations.clear();
    meta_.dependencies.clear();

    const fs::path tomlPath = fs::path(meta_.path) / "resa.toml";
    if (fs::exists(tomlPath)) {
        try {
            toml::table tbl = toml::parse_file(tomlPath.string());

            if (auto mod = tbl["module"].as_table()) {
                if (auto v = (*mod)["author"].value<std::string>()) meta_.author = *v;
                if (auto v = (*mod)["version"].value<std::string>()) meta_.version = *v;
                if (auto v = (*mod)["description"].value<std::string>()) meta_.description = *v;
                ReadTomlStringArray(mod->get("depends"), meta_.dependencies);
            }

            if (auto scripts = tbl["scripts"].as_table()) {
                ReadTomlStringArray(scripts->get("shared"), meta_.sharedScripts);
                ReadTomlStringArray(scripts->get("server"), meta_.serverScripts);
                ReadTomlStringArray(scripts->get("client"), meta_.clientScripts);
            }

            if (auto assets = tbl["assets"].as_table()) {
                if (auto v = (*assets)["compress"].value<std::string>()) meta_.assetCompression = *v;
                if (auto v = (*assets)["level"].value<int64_t>()) meta_.assetCompressionLevel = static_cast<int>(*v);
                ReadTomlStringArray(assets->get("files"), meta_.assetFiles);
            }

            if (auto modelsArr = tbl["models"].as_array()) {
                for (const auto& elem : *modelsArr) {
                    if (auto m = elem.as_table()) {
                        ResourceModelMeta modelMeta;
                        if (auto v = (*m)["id"].value<int64_t>()) modelMeta.id = static_cast<int32_t>(*v);
                        if (auto v = (*m)["base_id"].value<int64_t>()) modelMeta.baseId = static_cast<int32_t>(*v);
                        if (auto v = (*m)["type"].value<std::string>()) modelMeta.type = *v;
                        if (auto v = (*m)["mesh"].value<std::string>()) modelMeta.mesh = *v;
                        if (auto v = (*m)["txd"].value<std::string>()) modelMeta.txd = *v;
                        if (modelMeta.id > 0 && !modelMeta.mesh.empty()) {
                            meta_.models.push_back(std::move(modelMeta));
                        }
                    }
                }
            }

            if (auto animsArr = tbl["animations"].as_array()) {
                for (const auto& elem : *animsArr) {
                    if (auto a = elem.as_table()) {
                        ResourceAnimationMeta animMeta;
                        if (auto v = (*a)["lib"].value<std::string>()) animMeta.lib = *v;
                        if (auto v = (*a)["file"].value<std::string>()) animMeta.file = *v;
                        if (!animMeta.file.empty()) {
                            meta_.animations.push_back(std::move(animMeta));
                        }
                    }
                }
            }

            return true;
        } catch (const toml::parse_error& err) {
            if (manager_) {
                manager_->LogError(std::string("Error parsing resa.toml for ") + meta_.name + ": " + err.what());
            }
            return false;
        }
    }

    fs::path manifestPath = fs::path(meta_.path) / "fxmanifest.lua";
    if (!fs::exists(manifestPath)) {
        manifestPath = fs::path(meta_.path) / "resmanifest.lua";
    }

    if (!fs::exists(manifestPath)) {
        return false;
    }

    lua_State* L = luaL_newstate();
    if (!L) return false;
    luaL_openlibs(L);

    // Context for manifest parsing
    lua_pushlightuserdata(L, this);
    lua_setglobal(L, "__res_ptr");

    // Manifest DSL helper
    const char* dsl = R"lua(
        local res = __res_ptr

        function fx_version(v) end
        function game(g) end
        function author(a) __set_author(a) end
        function version(v) __set_version(v) end
        function description(d) __set_desc(d) end

        function server_scripts(tbl)
            if type(tbl) == "table" then
                for _, s in ipairs(tbl) do
                    __add_server_script(s)
                end
            elseif type(tbl) == "string" then
                __add_server_script(tbl)
            end
        end

        function shared_scripts(tbl)
            if type(tbl) == "table" then
                for _, s in ipairs(tbl) do
                    __add_shared_script(s)
                end
            elseif type(tbl) == "string" then
                __add_shared_script(tbl)
            end
        end

        function dependencies(tbl)
            if type(tbl) == "table" then
                for _, d in ipairs(tbl) do
                    __add_dependency(d)
                end
            end
        end
    )lua";

    luaL_dostring(L, dsl);

    // C callbacks for DSL
    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        Resource* self = static_cast<Resource*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (self && lua_isstring(L, 1)) self->meta_.author = lua_tostring(L, 1);
        return 0;
    }, 1);
    lua_setglobal(L, "__set_author");

    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        Resource* self = static_cast<Resource*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (self && lua_isstring(L, 1)) self->meta_.version = lua_tostring(L, 1);
        return 0;
    }, 1);
    lua_setglobal(L, "__set_version");

    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        Resource* self = static_cast<Resource*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (self && lua_isstring(L, 1)) self->meta_.description = lua_tostring(L, 1);
        return 0;
    }, 1);
    lua_setglobal(L, "__set_desc");

    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        Resource* self = static_cast<Resource*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (self && lua_isstring(L, 1)) self->meta_.serverScripts.push_back(lua_tostring(L, 1));
        return 0;
    }, 1);
    lua_setglobal(L, "__add_server_script");

    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        Resource* self = static_cast<Resource*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (self && lua_isstring(L, 1)) self->meta_.sharedScripts.push_back(lua_tostring(L, 1));
        return 0;
    }, 1);
    lua_setglobal(L, "__add_shared_script");

    lua_pushlightuserdata(L, this);
    lua_pushcclosure(L, [](lua_State* L) -> int {
        Resource* self = static_cast<Resource*>(lua_touserdata(L, lua_upvalueindex(1)));
        if (self && lua_isstring(L, 1)) self->meta_.dependencies.push_back(lua_tostring(L, 1));
        return 0;
    }, 1);
    lua_setglobal(L, "__add_dependency");

    if (luaL_dofile(L, manifestPath.string().c_str()) != LUA_OK) {
        const char* err = lua_tostring(L, -1);
        manager_->LogError(std::string("Error reading manifest for ") + meta_.name + ": " + (err ? err : ""));
        lua_close(L);
        return false;
    }

    lua_close(L);
    return true;
}

void Resource::InitLuaEnvironment() {
    L_ = luaL_newstate();
    if (!L_) return;

    ++generation_;
    luaL_openlibs(L_);
    RegisterBindings(L_, this);
}

void Resource::CleanupLuaEnvironment() {
    if (L_) {
        lua_close(L_);
        L_ = nullptr;
    }
}

bool Resource::ExecuteScript(const std::string& relativePath) {
    fs::path fullPath = fs::path(meta_.path) / relativePath;
    if (!fs::exists(fullPath)) {
        manager_->LogError("Script file not found: " + fullPath.string());
        return false;
    }

    if (luaL_dofile(L_, fullPath.string().c_str()) != LUA_OK) {
        const char* err = lua_tostring(L_, -1);
        manager_->LogError(std::string("[Lua Error in ") + meta_.name + " -> " + relativePath + "]: " + (err ? err : "unknown error"));
        lua_pop(L_, 1);
        return false;
    }

    return true;
}

bool Resource::Start() {
    if (state_ == ResourceState::Running) {
        manager_->Log("Resource " + meta_.name + " is already running.");
        return true;
    }

    state_ = ResourceState::Starting;
    manager_->Log("Starting resource: " + meta_.name);

    InitLuaEnvironment();
    if (!L_) {
        manager_->LogError("Failed to initialize Lua state for resource: " + meta_.name);
        state_ = ResourceState::Stopped;
        return false;
    }

    // Execute shared scripts first
    for (const auto& script : meta_.sharedScripts) {
        if (!ExecuteScript(script)) {
            Stop();
            return false;
        }
    }

    // Execute server scripts
    for (const auto& script : meta_.serverScripts) {
        if (!ExecuteScript(script)) {
            Stop();
            return false;
        }
    }

    state_ = ResourceState::Running;
    manager_->Log("Resource started: " + meta_.name + " (v" + meta_.version + ")");

    if (auto* assets = manager_->GetResaAssets()) {
        std::vector<std::string> allPatterns = meta_.assetFiles;
        allPatterns.insert(allPatterns.end(), meta_.clientScripts.begin(), meta_.clientScripts.end());
        allPatterns.insert(allPatterns.end(), meta_.sharedScripts.begin(), meta_.sharedScripts.end());

        if (!allPatterns.empty()) {
            std::vector<StringView> patternViews;
            patternViews.reserve(allPatterns.size());
            for (const auto& p : allPatterns) {
                patternViews.emplace_back(p.data(), p.size());
            }

            const CompressionMethod algo = meta_.assetCompression.empty()
                ? CompressionMethod::None
                : ParseCompressionName(meta_.assetCompression);
            const int level = meta_.assetCompression.empty() ? -1 : meta_.assetCompressionLevel;

            assets->registerResourceAssets(
                StringView(meta_.name.data(), meta_.name.size()),
                StringView(meta_.path.data(), meta_.path.size()),
                Span<const StringView>(patternViews.data(), patternViews.size()),
                algo,
                level);
        }

        for (const auto& modelMeta : meta_.models) {
            std::string typeLower = modelMeta.type;
            std::transform(typeLower.begin(), typeLower.end(), typeLower.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            ResaModelType modelType = ResaModelType::Skin;
            if (typeLower == "object") modelType = ResaModelType::Object;
            else if (typeLower == "vehicle") modelType = ResaModelType::Vehicle;

            const std::string meshVirtual = (modelMeta.mesh.find('/') != std::string::npos && modelMeta.mesh.rfind(meta_.name + "/", 0) == 0)
                ? modelMeta.mesh
                : (meta_.name + "/" + modelMeta.mesh);
            const std::string txdVirtual = modelMeta.txd.empty()
                ? ""
                : ((modelMeta.txd.rfind(meta_.name + "/", 0) == 0) ? modelMeta.txd : (meta_.name + "/" + modelMeta.txd));

            ResaModelDef def;
            def.id = modelMeta.id;
            def.baseId = modelMeta.baseId;
            def.type = modelType;
            def.meshPath = StringView(meshVirtual.data(), meshVirtual.size());
            def.txdPath = StringView(txdVirtual.data(), txdVirtual.size());
            assets->registerModel(StringView(meta_.name.data(), meta_.name.size()), def);
        }

        for (const auto& animMeta : meta_.animations) {
            std::error_code ec;
            const bool existsInResource = fs::exists(fs::path(meta_.path) / animMeta.file, ec);
            const std::string fileVirtual = (!existsInResource && animMeta.file.rfind(meta_.name + "/", 0) == 0)
                ? animMeta.file
                : (meta_.name + "/" + animMeta.file);
            const std::string& libName = animMeta.lib.empty() ? meta_.name : animMeta.lib;

            ResaAnimationDef def;
            def.lib = StringView(libName.data(), libName.size());
            def.filePath = StringView(fileVirtual.data(), fileVirtual.size());
            assets->registerAnimation(StringView(meta_.name.data(), meta_.name.size()), def);
        }
    }

    // Fire onResourceStart event
    std::vector<LuaValue> args = { meta_.name };
    EventManager::Get().TriggerEvent("onResourceStart", args);

    return true;
}

bool Resource::Stop() {
    if (state_ == ResourceState::Stopped || state_ == ResourceState::Stopping) {
        return true;
    }

    state_ = ResourceState::Stopping;
    manager_->Log("Stopping resource: " + meta_.name);

    // Fire onResourceStop event while stopping resource's Lua state is still active
    std::vector<LuaValue> args = { meta_.name };
    EventManager::Get().TriggerEvent("onResourceStop", args);

    EventManager::Get().RemoveListenersForResource(this);
    RemoveCommandsForResource(this);
    KillTimersForResource(this);
    CleanupMySQLForResource(this);
    if (manager_) {
        manager_->RemoveExportsForResource(meta_.name);
        if (auto* assets = manager_->GetResaAssets()) {
            assets->unregisterResourceAnimations(StringView(meta_.name.data(), meta_.name.size()));
            assets->unregisterResourceModels(StringView(meta_.name.data(), meta_.name.size()));
            assets->unregisterResourceAssets(StringView(meta_.name.data(), meta_.name.size()));
        }
    }
    CleanupLuaEnvironment();

    state_ = ResourceState::Stopped;
    manager_->Log("Resource stopped: " + meta_.name);
    return true;
}

bool Resource::Restart() {
    Stop();
    LoadManifest();
    return Start();
}

} // namespace Resa
