/* Laser Beam: the placeholder for bringing back a cut power (POWERK_LaserBeam). The power system's functions are not
 * mapped yet; once they are, their pins go in kPowerFunctions and the hooks that give Delsin the power go in
 * sspc_plugin_load. Until then it only says so and stays loaded (doing nothing). */
#include <sspc_plugin.h>

static const SspcFunction kPowerFunctions[] = {
    /* filled by the power-system research: {rva, size, prologue, fnv1a64, 0, 0} */
    {0, 0, 0, 0, 0, 0},
};
#define POWER_FUNCTION_COUNT 0 /* entries of kPowerFunctions in use */

SSPC_PLUGIN_EXPORT int sspc_plugin_load(const SspcApi* api) {
    if (POWER_FUNCTION_COUNT == 0) {
        api->log(SSPC_LOG_WARNING, "laser_beam: power-system addresses not set (see sdk/README.md)");
        return 0;
    }
    char error[256];
    for (int i = 0; i < POWER_FUNCTION_COUNT; ++i) {
        if (api->verify(&kPowerFunctions[i], error, sizeof(error)) != SSPC_OK) {
            api->log(SSPC_LOG_ERROR, error);
            return 1;
        }
    }
    return 0;
}
