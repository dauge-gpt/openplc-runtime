// SPDX-License-Identifier: GPL-3.0-only
// Copyright (c) 2026 Autonomy®

#ifndef PLC_BOOT_H
#define PLC_BOOT_H

#include <stdbool.h>

#include "../drivers/plugin_driver.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Plugin configuration files read at boot, relative to the runtime root. */
#define PLC_BOOT_PLUGINS_CONF "./plugins.conf"
#define PLC_BOOT_VPP_PLUGINS_CONF "./vpp_plugins.conf"

/* Fatal supervised launch-identity failure. The API must not retry this. */
#define PLC_EXIT_MANAGED_EXEC_UNVERIFIED 43

/** Outcome of the boot auto-start decision. */
typedef enum
{
    PLC_BOOT_START_SKIPPED_SAFE_MODE = 0,
    PLC_BOOT_START_HELD_BY_SWITCH,
    PLC_BOOT_START_BEGUN,
    PLC_BOOT_START_FAILED,
    PLC_BOOT_START_HELD_SWITCH_UNKNOWN,
    PLC_BOOT_START_HELD_MANAGED
} plc_boot_start_t;

/* Latch the native startup policy before creating any worker. Only a new
 * plc_main process can change the policy. Ordinary managed mode remains locked.
 * The explicit G1 simulation mode permits a load, but requires a native VX
 * plugin and its authenticated switch decision before the first scan. */
void plc_boot_enable_managed_mode(void);
bool plc_boot_is_managed(void);
void plc_boot_enable_g1_simulation(void);
bool plc_boot_is_g1_simulation(void);
bool plc_boot_start_is_locked(void);
/* Validate the initialized driver at every G1 program load. No driver, a
 * degraded/disabled provider or missing required callback fails closed. */
bool plc_boot_g1_plugin_ready(const plugin_driver_t *driver);

/**
 * @brief Load and init() the plugins before the boot auto-start decision.
 *
 * Loads plugins.conf and, when @p load_program_plugins is true and the native
 * boot is standalone, the program's vpp_plugins.conf, then calls init(). Plugin
 * start/stop requests are held from here until plc_boot_autostart() has
 * decided, so a plugin that reports its mode switch from init() only stores the
 * position and plc_boot_autostart() acts on it. Always pair this call with
 * plc_boot_autostart(), which releases the hold. The start transition
 * re-initialises the plugins exactly as before.
 *
 * @return 0 when every step succeeded, -1 otherwise (already logged; the boot
 *         continues, as it did before).
 */
int plc_boot_init_plugins(plugin_driver_t *driver, bool load_program_plugins);

/**
 * @brief Standalone auto-start after the switch gate reports RUN.
 *
 * Must run after plc_boot_init_plugins(), so the switch gate holds the position
 * the plugins reported rather than its RUN default. While a switch owner has not
 * reported since its init, waits up to PLC_SWITCH_REPORT_WAIT_MS inside the
 * request hold; still UNKNOWN then, it logs "no switch owner has reported a
 * position" and leaves the PLC stopped. Releases the plugin request hold on
 * every path. In managed boot and safe mode, no start is attempted. When a
 * standalone start was held by the switch, the gate is checked again after the
 * release: a flip to RUN while requests were held then starts the PLC here,
 * since its own request was dropped. A flip to STOP after a begun start is
 * corrected by the switch-movement reconciliation once the start lands.
 */
plc_boot_start_t plc_boot_autostart(bool safe_mode);

#ifdef __cplusplus
}
#endif

#endif // PLC_BOOT_H
