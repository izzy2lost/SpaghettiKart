#pragma once

#ifdef __ANDROID__

#include <cstdint>

namespace AndroidControllerPorts {

/**
 * Hands out controller ports on Android. Call once per frame on the game thread.
 *
 * Out of the box libultraship puts every SDL gamepad on port 1 and leaves the
 * other ports empty. On Android "every gamepad" includes the on-screen
 * controller and button-only system devices such as a TV remote or Shield's
 * "virtual-search", so a second player had to fix the ports by hand. That fix
 * was then lost whenever any controller connected or disconnected, because
 * libultraship blocks every device on ports 2-4 again when it rescans.
 *
 * This gives each physical gamepad its own port in the order it connects. It
 * keeps the on-screen controller and button-only devices (such as Shield's
 * "virtual-search") on port 1 only. It also restores manual port choices
 * after a rescan, and loads the default gamepad mappings on a port that has none.
 */
void Update();

} // namespace AndroidControllerPorts

/** SDL instance id of the on-screen controller, or -1 if it is not attached. */
int32_t AndroidBridge_GetTouchControllerInstanceId();

#endif // __ANDROID__
