#ifdef __ANDROID__

#include "AndroidControllerPorts.h"

#include <SDL2/SDL.h>
#include <android/log.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ship/Context.h"
#include "ship/controller/controldeck/ControlDeck.h"
#include "ship/controller/controldevice/controller/Controller.h"
#include "ship/controller/physicaldevice/ConnectedPhysicalDeviceManager.h"

namespace AndroidControllerPorts {
namespace {

constexpr uint8_t kPortCount = 4;

enum class DeviceKind {
    Touch,   // our on-screen controller
    Gamepad, // a real pad with a stick
    Other,   // remotes, "virtual-search" and other button-only devices; port 1 only
};

constexpr const char* kKindNames[] = { "touch", "gamepad", "button-only" };

std::unordered_set<int32_t> sKnownDevices;
std::array<std::unordered_set<int32_t>, kPortCount> sIgnoredSnapshot;

bool NameContains(std::string name, const char* needle) {
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
    return name.find(needle) != std::string::npos;
}

DeviceKind Classify(int32_t instanceId, const std::string& name) {
    if (instanceId == AndroidBridge_GetTouchControllerInstanceId()) {
        return DeviceKind::Touch;
    }
    if (NameContains(name, "virtual") || NameContains(name, "remote")) {
        return DeviceKind::Other;
    }
    // Android reports remotes and similar devices as gamepads. Real pads have a
    // stick, or are at least a controller model SDL recognises (a d-pad-only
    // pad or an arcade stick); anything else is a button-only device.
    SDL_GameController* gamepad = SDL_GameControllerFromInstanceID(instanceId);
    SDL_Joystick* joystick = gamepad != nullptr ? SDL_GameControllerGetJoystick(gamepad) : nullptr;
    if (joystick == nullptr) {
        return DeviceKind::Other;
    }
    if (SDL_JoystickNumAxes(joystick) >= 2) {
        return DeviceKind::Gamepad;
    }
    const SDL_GameControllerType type = SDL_GameControllerGetType(gamepad);
    if (type != SDL_CONTROLLER_TYPE_UNKNOWN && type != SDL_CONTROLLER_TYPE_VIRTUAL) {
        return DeviceKind::Gamepad;
    }
    return DeviceKind::Other;
}

void AllowOnlyOn(Ship::ConnectedPhysicalDeviceManager& manager, int32_t instanceId, int port) {
    for (uint8_t p = 0; p < kPortCount; p++) {
        if (p == port) {
            manager.UnignoreInstanceIdForPort(p, instanceId);
        } else {
            manager.IgnoreInstanceIdForPort(p, instanceId);
        }
    }
}

/**
 * Ports 2-4 start with no gamepad mappings, so a pad placed there did nothing
 * until the user picked "Gamepad (SDL)" defaults in the menu. Do that for
 * them, but never touch a port that already has gamepad mappings.
 */
void EnsureGamepadMappings(Ship::ControlDeck& deck, int port) {
    auto controller = deck.GetControllerByPort(port);
    if (controller != nullptr && !controller->HasMappingsForPhysicalDeviceType(Ship::PhysicalDeviceType::SDLGamepad)) {
        controller->AddDefaultMappings(Ship::PhysicalDeviceType::SDLGamepad);
    }
}

} // namespace

void Update() {
    auto* context = Ship::Context::GetRawInstance();
    if (context == nullptr || context->GetControlDeck() == nullptr) {
        return;
    }
    auto manager = context->GetControlDeck()->GetConnectedPhysicalDeviceManager();
    if (manager == nullptr) {
        return;
    }

    const auto names = manager->GetConnectedSDLGamepadNames();
    std::unordered_set<int32_t> current;
    for (const auto& [instanceId, name] : names) {
        current.insert(instanceId);
    }

    if (current != sKnownDevices) {
        // libultraship rescans whenever a device comes or goes, and the rescan
        // re-blocks every device on ports 2-4. Put back what the ports looked
        // like for devices that were already here.
        for (int32_t instanceId : current) {
            if (!sKnownDevices.contains(instanceId)) {
                continue;
            }
            for (uint8_t p = 0; p < kPortCount; p++) {
                if (sIgnoredSnapshot[p].contains(instanceId)) {
                    manager->IgnoreInstanceIdForPort(p, instanceId);
                } else {
                    manager->UnignoreInstanceIdForPort(p, instanceId);
                }
            }
        }

        // SDL hands out increasing instance ids, so sorting places new pads in
        // the order they connected.
        std::vector<int32_t> added;
        for (int32_t instanceId : current) {
            if (!sKnownDevices.contains(instanceId)) {
                added.push_back(instanceId);
            }
        }
        std::sort(added.begin(), added.end());

        // Pads that already have their port. New pads still waiting their turn
        // only show up on port 1 because of the rescan, so they don't count.
        std::unordered_set<int32_t> placed;
        for (int32_t instanceId : current) {
            if (sKnownDevices.contains(instanceId)) {
                placed.insert(instanceId);
            }
        }

        for (int32_t instanceId : added) {
            switch (Classify(instanceId, names.at(instanceId))) {
                case DeviceKind::Touch:
                    AllowOnlyOn(*manager, instanceId, 0);
                    break;
                case DeviceKind::Other:
                    // Port 1 only. A Shield user found port 1 needed its
                    // "virtual-search" device while port 2 worked without it.
                    AllowOnlyOn(*manager, instanceId, 0);
                    break;
                case DeviceKind::Gamepad: {
                    // First port that no other real pad is using. With every
                    // port taken the pad is left unassigned for the user to place.
                    int freePort = -1;
                    for (uint8_t p = 0; p < kPortCount && freePort < 0; p++) {
                        bool taken = false;
                        for (int32_t other : placed) {
                            if (!manager->PortIsIgnoringInstanceId(p, other) &&
                                Classify(other, names.at(other)) == DeviceKind::Gamepad) {
                                taken = true;
                                break;
                            }
                        }
                        if (!taken) {
                            freePort = p;
                        }
                    }
                    AllowOnlyOn(*manager, instanceId, freePort);
                    if (freePort >= 0) {
                        EnsureGamepadMappings(*context->GetControlDeck(), freePort);
                    }
                    break;
                }
            }
            placed.insert(instanceId);
        }

        for (const auto& [instanceId, name] : names) {
            std::string ports;
            for (uint8_t p = 0; p < kPortCount; p++) {
                if (!manager->PortIsIgnoringInstanceId(p, instanceId)) {
                    ports += std::to_string(p + 1) + " ";
                }
            }
            __android_log_print(ANDROID_LOG_INFO, "SpaghettiKart", "Controller %d \"%s\" (%s): ports %s",
                                instanceId, name.c_str(), kKindNames[static_cast<int>(Classify(instanceId, name))],
                                ports.empty() ? "none" : ports.c_str());
        }

        sKnownDevices = current;
    }

    // Remember the current ports, including changes made in the menu, so the
    // next rescan can restore them.
    for (uint8_t p = 0; p < kPortCount; p++) {
        sIgnoredSnapshot[p] = manager->GetIgnoredInstanceIdsForPort(p);
    }
}

} // namespace AndroidControllerPorts

#endif // __ANDROID__
