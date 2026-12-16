/*
 *  resa-multiplayer (resam)
 *  Component Header
 */

#pragma once

#include "lua_defs.hpp"
#include "resource.hpp"
#include "resource_manager.hpp"
#include "event_manager.hpp"
#include "bindings.hpp"
#include <Server/Components/Console/console.hpp>
#include <Server/Components/Dialogs/dialogs.hpp>
#include <Server/Components/Vehicles/vehicles.hpp>
#include <Server/Components/Pickups/pickups.hpp>
#include <Server/Components/TextLabels/textlabels.hpp>
#include <Server/Components/Objects/objects.hpp>
#include <Server/Components/Timers/timers.hpp>
#include <Server/Components/Checkpoints/checkpoints.hpp>
#include <Server/Components/Actors/actors.hpp>
#include <Server/Components/Variables/variables.hpp>
#include <Server/Components/Classes/classes.hpp>
#include <Server/Components/ResaAssets/resa_assets.hpp>
#include <bitstream.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <vector>

namespace Resa {

class LuaComponent final : public IComponent,
                           public ConsoleEventHandler,
                           public PlayerConnectEventHandler,
                           public PlayerSpawnEventHandler,
                           public PlayerTextEventHandler,
                           public PlayerShotEventHandler,
                           public PlayerDamageEventHandler,
                           public PlayerChangeEventHandler,
                           public PlayerClickEventHandler,
                           public PlayerStreamEventHandler,
                           public PlayerUpdateEventHandler,
                           public VehicleEventHandler,
                           public PickupEventHandler,
                           public PlayerCheckpointEventHandler,
                           public ActorEventHandler,
                           public ObjectEventHandler,
                           public ClassEventHandler,
                           public PlayerDialogEventHandler,
                           public ResaAssetsEventHandler {
public:
    PROVIDE_UID(Lua_UID)

    LuaComponent() = default;
    ~LuaComponent() override = default;

    StringView componentName() const override {
        return "Lua";
    }

    SemanticVersion componentVersion() const override {
        return SemanticVersion(1, 0, 0, 0);
    }

    void onLoad(ICore* c) override {
        core_ = c;
    }

    void onInit(IComponentList* components) override {
        components_ = components;
        console_ = components->queryComponent<IConsoleComponent>();
        if (console_) {
            console_->getEventDispatcher().addEventHandler(this);
        }
        dialogs_ = components->queryComponent<IDialogsComponent>();
        if (dialogs_) {
            dialogs_->getEventDispatcher().addEventHandler(this);
        }
        vehicles_ = components->queryComponent<IVehiclesComponent>();
        if (vehicles_) {
            vehicles_->getEventDispatcher().addEventHandler(this);
        }
        pickups_ = components->queryComponent<IPickupsComponent>();
        if (pickups_) {
            pickups_->getEventDispatcher().addEventHandler(this);
        }
        checkpoints_ = components->queryComponent<ICheckpointsComponent>();
        if (checkpoints_) {
            checkpoints_->getEventDispatcher().addEventHandler(this);
        }
        actors_ = components->queryComponent<IActorsComponent>();
        if (actors_) {
            actors_->getEventDispatcher().addEventHandler(this);
        }
        objects_ = components->queryComponent<IObjectsComponent>();
        if (objects_) {
            objects_->getEventDispatcher().addEventHandler(this);
        }
        classes_ = components->queryComponent<IClassesComponent>();
        if (classes_) {
            classes_->getEventDispatcher().addEventHandler(this);
        }
        resaAssets_ = components->queryComponent<IResaAssetsComponent>();
        if (resaAssets_) {
            resaAssets_->getEventDispatcher().addEventHandler(this);
        }
    }

    void onReady() override {
        ResourceManager::Get().Init(core_, components_);

        if (core_) {
            core_->getPlayers().getPlayerConnectDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerSpawnDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerTextDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerShotDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerDamageDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerChangeDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerClickDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerStreamDispatcher().addEventHandler(this);
            core_->getPlayers().getPlayerUpdateDispatcher().addEventHandler(this);
            core_->addPerPacketInEventHandler<251>(&resaNetHandler_);
        }

        // Auto-start all discovered resources in resources/
        std::vector<std::string> resourceNames;
        for (const auto& pair : ResourceManager::Get().GetResources()) {
            resourceNames.push_back(pair.first);
        }
        std::sort(resourceNames.begin(), resourceNames.end());
        for (const auto& name : resourceNames) {
            ResourceManager::Get().StartResource(name);
        }
    }

    void onFree(IComponent* component) override {
        if (component == console_) {
            console_ = nullptr;
        }
        if (component == dialogs_) {
            dialogs_ = nullptr;
        }
        if (component == vehicles_) {
            vehicles_ = nullptr;
        }
        if (component == pickups_) {
            pickups_ = nullptr;
        }
        if (component == checkpoints_) {
            checkpoints_ = nullptr;
        }
        if (component == actors_) {
            actors_ = nullptr;
        }
        if (component == objects_) {
            objects_ = nullptr;
        }
        if (component == classes_) {
            classes_ = nullptr;
        }
        if (component == resaAssets_) {
            resaAssets_ = nullptr;
            ResourceManager::Get().ClearResaAssets();
        }
    }

    void free() override {
        ResourceManager::Get().Shutdown();
        if (console_) {
            console_->getEventDispatcher().removeEventHandler(this);
        }
        if (dialogs_) {
            dialogs_->getEventDispatcher().removeEventHandler(this);
        }
        if (vehicles_) {
            vehicles_->getEventDispatcher().removeEventHandler(this);
        }
        if (pickups_) {
            pickups_->getEventDispatcher().removeEventHandler(this);
        }
        if (checkpoints_) {
            checkpoints_->getEventDispatcher().removeEventHandler(this);
        }
        if (actors_) {
            actors_->getEventDispatcher().removeEventHandler(this);
        }
        if (objects_) {
            objects_->getEventDispatcher().removeEventHandler(this);
        }
        if (classes_) {
            classes_->getEventDispatcher().removeEventHandler(this);
        }
        if (core_) {
            core_->removePerPacketInEventHandler<251>(&resaNetHandler_);
            core_->getPlayers().getPlayerConnectDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerSpawnDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerTextDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerShotDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerDamageDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerChangeDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerClickDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerStreamDispatcher().removeEventHandler(this);
            core_->getPlayers().getPlayerUpdateDispatcher().removeEventHandler(this);
        }
        delete this;
    }

    void reset() override {
        // Handle server GMX / reset
        ResourceManager::Get().Refresh();
    }

    // ConsoleEventHandler implementation
    bool onConsoleText(StringView command, StringView parameters, const ConsoleCommandSenderData& sender) override {
        std::string cmd(command.data(), command.length());
        std::string params(parameters.data(), parameters.length());

        if (cmd == "start") {
            if (params.empty()) {
                ResourceManager::Get().Log("Usage: start <resourceName>");
            } else {
                ResourceManager::Get().StartResource(params);
            }
            return true;
        } else if (cmd == "stop") {
            if (params.empty()) {
                ResourceManager::Get().Log("Usage: stop <resourceName>");
            } else {
                ResourceManager::Get().StopResource(params);
            }
            return true;
        } else if (cmd == "restart") {
            if (params.empty()) {
                ResourceManager::Get().Log("Usage: restart <resourceName>");
            } else {
                ResourceManager::Get().RestartResource(params);
            }
            return true;
        } else if (cmd == "ensure") {
            if (params.empty()) {
                ResourceManager::Get().Log("Usage: ensure <resourceName>");
            } else {
                ResourceManager::Get().EnsureResource(params);
            }
            return true;
        } else if (cmd == "refresh") {
            ResourceManager::Get().Refresh();
            return true;
        } else if (cmd == "resources") {
            const auto& list = ResourceManager::Get().GetResources();
            ResourceManager::Get().Log("--- Resa Resources (" + std::to_string(list.size()) + ") ---");
            for (const auto& pair : list) {
                std::string st = "stopped";
                if (pair.second->GetState() == ResourceState::Running) st = "running";
                else if (pair.second->GetState() == ResourceState::Starting) st = "starting";
                else if (pair.second->GetState() == ResourceState::Stopping) st = "stopping";
                ResourceManager::Get().Log("  - " + pair.first + " [" + st + "] v" + pair.second->GetMeta().version);
            }
            return true;
        }

        return false;
    }

    void onRconLoginAttempt(IPlayer& player, StringView password, bool success) override {
        std::string pass(password.data(), password.length());
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            pass,
            success
        };
        EventManager::Get().TriggerEvent("rconLoginAttempt", args);
    }

    // PlayerConnectEventHandler implementation
    void onPlayerConnect(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerConnect", args);
    }

    void onPlayerDisconnect(IPlayer& player, PeerDisconnectReason reason) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()), static_cast<int>(reason) };
        EventManager::Get().TriggerEvent("playerDisconnect", args);
    }

    // PlayerSpawnEventHandler implementation
    bool onPlayerRequestSpawn(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerRequestSpawn", args);
        return true;
    }

    void onPlayerSpawn(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerSpawn", args);
    }

    // PlayerTextEventHandler implementation
    bool onPlayerText(IPlayer& player, StringView message) override {
        std::string msg(message.data(), message.length());
        std::vector<LuaValue> args = { static_cast<int>(player.getID()), msg };
        EventManager::Get().TriggerEvent("chatMessage", args);
        return true;
    }

    bool onPlayerCommandText(IPlayer& player, StringView message) override {
        std::string cmd(message.data(), message.length());
        DispatchCommand(static_cast<int>(player.getID()), cmd);
        std::vector<LuaValue> args = { static_cast<int>(player.getID()), cmd };
        EventManager::Get().TriggerEvent("playerCommand", args);
        return true;
    }

    // PlayerDamageEventHandler implementation
    void onPlayerDeath(IPlayer& player, IPlayer* killer, int reason) override {
        int killerId = killer ? static_cast<int>(killer->getID()) : -1;
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            killerId,
            reason
        };
        EventManager::Get().TriggerEvent("playerDeath", args);
    }

    void onPlayerTakeDamage(IPlayer& player, IPlayer* from, float amount, unsigned weapon, BodyPart part) override {
        int fromId = from ? static_cast<int>(from->getID()) : -1;
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            fromId,
            static_cast<double>(amount),
            static_cast<int>(weapon),
            static_cast<int>(part)
        };
        EventManager::Get().TriggerEvent("playerTakeDamage", args);
    }

    void onPlayerGiveDamage(IPlayer& player, IPlayer& to, float amount, unsigned weapon, BodyPart part) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(to.getID()),
            static_cast<double>(amount),
            static_cast<int>(weapon),
            static_cast<int>(part)
        };
        EventManager::Get().TriggerEvent("playerGiveDamage", args);
    }

    // PlayerChangeEventHandler implementation
    void onPlayerKeyStateChange(IPlayer& player, uint32_t newKeys, uint32_t oldKeys) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(newKeys),
            static_cast<int>(oldKeys)
        };
        EventManager::Get().TriggerEvent("playerKeyStateChange", args);
    }

    void onPlayerStateChange(IPlayer& player, PlayerState newState, PlayerState oldState) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(newState),
            static_cast<int>(oldState)
        };
        EventManager::Get().TriggerEvent("playerStateChange", args);
    }

    void onPlayerInteriorChange(IPlayer& player, unsigned newInterior, unsigned oldInterior) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(newInterior),
            static_cast<int>(oldInterior)
        };
        EventManager::Get().TriggerEvent("playerInteriorChange", args);
    }

    // PlayerStreamEventHandler implementation
    void onPlayerStreamIn(IPlayer& player, IPlayer& forPlayer) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(forPlayer.getID())
        };
        EventManager::Get().TriggerEvent("playerStreamIn", args);
    }

    void onPlayerStreamOut(IPlayer& player, IPlayer& forPlayer) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(forPlayer.getID())
        };
        EventManager::Get().TriggerEvent("playerStreamOut", args);
    }

    // PlayerUpdateEventHandler implementation
    bool onPlayerUpdate(IPlayer& player, TimePoint now) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID())
        };
        EventManager::Get().TriggerEvent("playerUpdate", args);
        return true;
    }

    // PlayerClickEventHandler implementation
    void onPlayerClickMap(IPlayer& player, Vector3 pos) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<double>(pos.x),
            static_cast<double>(pos.y),
            static_cast<double>(pos.z)
        };
        EventManager::Get().TriggerEvent("playerClickMap", args);
    }

    void onPlayerClickPlayer(IPlayer& player, IPlayer& clicked, PlayerClickSource source) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(clicked.getID()),
            static_cast<int>(source)
        };
        EventManager::Get().TriggerEvent("playerClickPlayer", args);
    }

    // PlayerShotEventHandler implementation
    bool onPlayerShotMissed(IPlayer& player, const PlayerBulletData& bulletData) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(bulletData.weapon),
            0,
            0,
            static_cast<double>(bulletData.hitPos.x),
            static_cast<double>(bulletData.hitPos.y),
            static_cast<double>(bulletData.hitPos.z)
        };
        EventManager::Get().TriggerEvent("playerWeaponShot", args);
        return true;
    }

    bool onPlayerShotPlayer(IPlayer& player, IPlayer& target, const PlayerBulletData& bulletData) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(bulletData.weapon),
            1,
            static_cast<int>(target.getID()),
            static_cast<double>(bulletData.hitPos.x),
            static_cast<double>(bulletData.hitPos.y),
            static_cast<double>(bulletData.hitPos.z)
        };
        EventManager::Get().TriggerEvent("playerWeaponShot", args);
        return true;
    }

    bool onPlayerShotVehicle(IPlayer& player, IVehicle& target, const PlayerBulletData& bulletData) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(bulletData.weapon),
            2,
            static_cast<int>(target.getID()),
            static_cast<double>(bulletData.hitPos.x),
            static_cast<double>(bulletData.hitPos.y),
            static_cast<double>(bulletData.hitPos.z)
        };
        EventManager::Get().TriggerEvent("playerWeaponShot", args);
        return true;
    }

    bool onPlayerShotObject(IPlayer& player, IObject& target, const PlayerBulletData& bulletData) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(bulletData.weapon),
            3,
            static_cast<int>(target.getID()),
            static_cast<double>(bulletData.hitPos.x),
            static_cast<double>(bulletData.hitPos.y),
            static_cast<double>(bulletData.hitPos.z)
        };
        EventManager::Get().TriggerEvent("playerWeaponShot", args);
        return true;
    }

    bool onPlayerShotPlayerObject(IPlayer& player, IPlayerObject& target, const PlayerBulletData& bulletData) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(bulletData.weapon),
            4,
            static_cast<int>(target.getID()),
            static_cast<double>(bulletData.hitPos.x),
            static_cast<double>(bulletData.hitPos.y),
            static_cast<double>(bulletData.hitPos.z)
        };
        EventManager::Get().TriggerEvent("playerWeaponShot", args);
        return true;
    }

    // VehicleEventHandler implementation
    void onPlayerEnterVehicle(IPlayer& player, IVehicle& vehicle, bool passenger) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(vehicle.getID()),
            passenger
        };
        EventManager::Get().TriggerEvent("playerEnterVehicle", args);
    }

    void onPlayerExitVehicle(IPlayer& player, IVehicle& vehicle) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(vehicle.getID())
        };
        EventManager::Get().TriggerEvent("playerExitVehicle", args);
    }

    void onVehicleDeath(IVehicle& vehicle, IPlayer& player) override {
        std::vector<LuaValue> args = {
            static_cast<int>(vehicle.getID()),
            static_cast<int>(player.getID())
        };
        EventManager::Get().TriggerEvent("vehicleDeath", args);
    }

    bool onVehicleMod(IPlayer& player, IVehicle& vehicle, int component) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(vehicle.getID()),
            component
        };
        EventManager::Get().TriggerEvent("vehicleMod", args);
        return true;
    }

    bool onVehiclePaintJob(IPlayer& player, IVehicle& vehicle, int paintJob) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(vehicle.getID()),
            paintJob
        };
        EventManager::Get().TriggerEvent("vehiclePaintjob", args);
        return true;
    }

    bool onVehicleRespray(IPlayer& player, IVehicle& vehicle, int colour1, int colour2) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(vehicle.getID()),
            colour1,
            colour2
        };
        EventManager::Get().TriggerEvent("vehicleRespray", args);
        return true;
    }

    void onVehicleSpawn(IVehicle& vehicle) override {
        std::vector<LuaValue> args = { static_cast<int>(vehicle.getID()) };
        EventManager::Get().TriggerEvent("vehicleSpawn", args);
    }

    void onEnterExitModShop(IPlayer& player, bool enterexit, int interiorID) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            enterexit,
            interiorID
        };
        EventManager::Get().TriggerEvent("enterExitModShop", args);
    }

    void onVehicleStreamIn(IVehicle& vehicle, IPlayer& player) override {
        std::vector<LuaValue> args = {
            static_cast<int>(vehicle.getID()),
            static_cast<int>(player.getID())
        };
        EventManager::Get().TriggerEvent("vehicleStreamIn", args);
    }

    void onVehicleStreamOut(IVehicle& vehicle, IPlayer& player) override {
        std::vector<LuaValue> args = {
            static_cast<int>(vehicle.getID()),
            static_cast<int>(player.getID())
        };
        EventManager::Get().TriggerEvent("vehicleStreamOut", args);
    }

    void onVehicleDamageStatusUpdate(IVehicle& vehicle, IPlayer& player) override {
        std::vector<LuaValue> args = {
            static_cast<int>(vehicle.getID()),
            static_cast<int>(player.getID())
        };
        EventManager::Get().TriggerEvent("vehicleDamageStatusUpdate", args);
    }

    bool onUnoccupiedVehicleUpdate(IVehicle& vehicle, IPlayer& player, UnoccupiedVehicleUpdate const updateData) override {
        std::vector<LuaValue> args = {
            static_cast<int>(vehicle.getID()),
            static_cast<int>(player.getID()),
            static_cast<int>(updateData.seat),
            static_cast<double>(updateData.position.x),
            static_cast<double>(updateData.position.y),
            static_cast<double>(updateData.position.z),
            static_cast<double>(updateData.velocity.x),
            static_cast<double>(updateData.velocity.y),
            static_cast<double>(updateData.velocity.z)
        };
        EventManager::Get().TriggerEvent("unoccupiedVehicleUpdate", args);
        return true;
    }

    bool onTrailerUpdate(IPlayer& player, IVehicle& trailer) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(trailer.getID())
        };
        EventManager::Get().TriggerEvent("trailerUpdate", args);
        return true;
    }

    bool onVehicleSirenStateChange(IPlayer& player, IVehicle& vehicle, uint8_t sirenState) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(vehicle.getID()),
            static_cast<int>(sirenState)
        };
        EventManager::Get().TriggerEvent("vehicleSirenStateChange", args);
        return true;
    }

    // PickupEventHandler implementation
    void onPlayerPickUpPickup(IPlayer& player, IPickup& pickup) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(pickup.getID())
        };
        EventManager::Get().TriggerEvent("playerPickUpPickup", args);
    }

    // PlayerCheckpointEventHandler implementation
    void onPlayerEnterCheckpoint(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerEnterCheckpoint", args);
    }

    void onPlayerLeaveCheckpoint(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerLeaveCheckpoint", args);
    }

    void onPlayerEnterRaceCheckpoint(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerEnterRaceCheckpoint", args);
    }

    void onPlayerLeaveRaceCheckpoint(IPlayer& player) override {
        std::vector<LuaValue> args = { static_cast<int>(player.getID()) };
        EventManager::Get().TriggerEvent("playerLeaveRaceCheckpoint", args);
    }

    // ActorEventHandler implementation
    void onPlayerGiveDamageActor(IPlayer& player, IActor& actor, float amount, unsigned weapon, BodyPart part) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(actor.getID()),
            static_cast<double>(amount),
            static_cast<int>(weapon),
            static_cast<int>(part)
        };
        EventManager::Get().TriggerEvent("playerGiveDamageActor", args);
    }

    void onActorStreamIn(IActor& actor, IPlayer& forPlayer) override {
        std::vector<LuaValue> args = {
            static_cast<int>(actor.getID()),
            static_cast<int>(forPlayer.getID())
        };
        EventManager::Get().TriggerEvent("actorStreamIn", args);
    }

    void onActorStreamOut(IActor& actor, IPlayer& forPlayer) override {
        std::vector<LuaValue> args = {
            static_cast<int>(actor.getID()),
            static_cast<int>(forPlayer.getID())
        };
        EventManager::Get().TriggerEvent("actorStreamOut", args);
    }

    // ObjectEventHandler implementation
    void onMoved(IObject& object) override {
        std::vector<LuaValue> args = { static_cast<int>(object.getID()) };
        EventManager::Get().TriggerEvent("objectMoved", args);
    }

    void onPlayerObjectMoved(IPlayer& player, IPlayerObject& object) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(object.getID())
        };
        EventManager::Get().TriggerEvent("playerObjectMoved", args);
    }

    void onObjectSelected(IPlayer& player, IObject& object, int model, Vector3 position) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(ObjectSelectType_Global),
            static_cast<int>(object.getID()),
            model,
            static_cast<double>(position.x),
            static_cast<double>(position.y),
            static_cast<double>(position.z)
        };
        EventManager::Get().TriggerEvent("playerSelectObject", args);
    }

    void onPlayerObjectSelected(IPlayer& player, IPlayerObject& object, int model, Vector3 position) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(ObjectSelectType_Player),
            static_cast<int>(object.getID()),
            model,
            static_cast<double>(position.x),
            static_cast<double>(position.y),
            static_cast<double>(position.z)
        };
        EventManager::Get().TriggerEvent("playerSelectObject", args);
    }

    void onObjectEdited(IPlayer& player, IObject& object, ObjectEditResponse response, Vector3 offset, Vector3 rotation) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            false,
            static_cast<int>(object.getID()),
            static_cast<int>(response),
            static_cast<double>(offset.x),
            static_cast<double>(offset.y),
            static_cast<double>(offset.z),
            static_cast<double>(rotation.x),
            static_cast<double>(rotation.y),
            static_cast<double>(rotation.z)
        };
        EventManager::Get().TriggerEvent("playerEditObject", args);
    }

    void onPlayerObjectEdited(IPlayer& player, IPlayerObject& object, ObjectEditResponse response, Vector3 offset, Vector3 rotation) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            true,
            static_cast<int>(object.getID()),
            static_cast<int>(response),
            static_cast<double>(offset.x),
            static_cast<double>(offset.y),
            static_cast<double>(offset.z),
            static_cast<double>(rotation.x),
            static_cast<double>(rotation.y),
            static_cast<double>(rotation.z)
        };
        EventManager::Get().TriggerEvent("playerEditObject", args);
    }

    void onPlayerAttachedObjectEdited(IPlayer& player, int index, bool saved, const ObjectAttachmentSlotData& data) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            saved,
            index,
            data.model,
            data.bone,
            static_cast<double>(data.offset.x),
            static_cast<double>(data.offset.y),
            static_cast<double>(data.offset.z),
            static_cast<double>(data.rotation.x),
            static_cast<double>(data.rotation.y),
            static_cast<double>(data.rotation.z),
            static_cast<double>(data.scale.x),
            static_cast<double>(data.scale.y),
            static_cast<double>(data.scale.z)
        };
        EventManager::Get().TriggerEvent("playerEditAttachedObject", args);
    }

    // ClassEventHandler implementation
    bool onPlayerRequestClass(IPlayer& player, unsigned int classId) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<int>(classId)
        };
        EventManager::Get().TriggerEvent("playerRequestClass", args);
        return true;
    }

    // PlayerDialogEventHandler implementation
    void onDialogResponse(IPlayer& player, int dialogId, DialogResponse response, int listItem, StringView inputText) override {
        std::string text(inputText.data(), inputText.length());
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            dialogId,
            static_cast<int>(response),
            listItem,
            text
        };
        EventManager::Get().TriggerEvent("playerDialogResponse", args);
    }

    // ResaAssetsEventHandler implementation
    void onPlayerAssetsProgress(IPlayer& player, uint32_t downloadedFiles, uint32_t totalFiles, uint64_t downloadedBytes, uint64_t totalBytes) override {
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            static_cast<double>(downloadedBytes),
            static_cast<double>(totalBytes),
            static_cast<int>(downloadedFiles),
            static_cast<int>(totalFiles)
        };
        EventManager::Get().TriggerEvent("playerAssetsProgress", args);
    }

    void onPlayerAssetsReady(IPlayer& player, StringView manifestHash) override {
        std::string hash(manifestHash.data(), manifestHash.size());
        std::vector<LuaValue> args = {
            static_cast<int>(player.getID()),
            hash
        };
        EventManager::Get().TriggerEvent("playerAssetsReady", args);
    }

private:
    ICore* core_ = nullptr;
    IComponentList* components_ = nullptr;
    IConsoleComponent* console_ = nullptr;
    IDialogsComponent* dialogs_ = nullptr;
    IVehiclesComponent* vehicles_ = nullptr;
    IPickupsComponent* pickups_ = nullptr;
    ICheckpointsComponent* checkpoints_ = nullptr;
    IActorsComponent* actors_ = nullptr;
    IObjectsComponent* objects_ = nullptr;
    IClassesComponent* classes_ = nullptr;
    IResaAssetsComponent* resaAssets_ = nullptr;

    struct ResaNetHandler final : public SingleNetworkInEventHandler {
        bool onReceive(IPlayer& peer, NetworkBitStream& bs) override {
            uint16_t msgType = 0;
            if (!bs.readUINT16(msgType)) {
                return false;
            }
            if (msgType != 2) { // ResaNetMessageType::LuaServerEvent
                return false;
            }

            uint16_t nameLen = 0;
            if (!bs.readUINT16(nameLen) || nameLen == 0) {
                return false;
            }
            std::string eventName(nameLen, '\0');
            if (!bs.readArray(Span<uint8_t>(reinterpret_cast<uint8_t*>(eventName.data()), nameLen))) {
                return false;
            }

            uint32_t argsLen = 0;
            if (!bs.readUINT32(argsLen) || argsLen > 1048576u) {
                return false;
            }
            std::string argsJson;
            if (argsLen > 0) {
                argsJson.resize(argsLen);
                if (!bs.readArray(Span<uint8_t>(reinterpret_cast<uint8_t*>(argsJson.data()), argsLen))) {
                    return false;
                }
            }

            if (!EventManager::Get().IsNetEventRegistered(eventName)) {
                return true;
            }

            std::vector<LuaValue> args;
            if (!argsJson.empty()) {
                try {
                    nlohmann::json parsed = nlohmann::json::parse(argsJson);
                    auto pushJsonArg = [&args](const nlohmann::json& item) {
                        if (item.is_boolean()) {
                            args.push_back(item.get<bool>());
                        } else if (item.is_number_integer()) {
                            args.push_back(item.get<int>());
                        } else if (item.is_number_float()) {
                            args.push_back(item.get<double>());
                        } else if (item.is_string()) {
                            args.push_back(item.get<std::string>());
                        } else if (item.is_null()) {
                            args.push_back(std::monostate{});
                        } else {
                            args.push_back(item.dump());
                        }
                    };
                    if (parsed.is_array()) {
                        args.reserve(parsed.size());
                        for (const auto& item : parsed) {
                            pushJsonArg(item);
                        }
                    } else {
                        pushJsonArg(parsed);
                    }
                } catch (...) {
                    return true;
                }
            }

            EventManager::Get().TriggerNetEvent(eventName, peer.getID(), args);
            return true;
        }
    } resaNetHandler_;
};

} // namespace Resa
