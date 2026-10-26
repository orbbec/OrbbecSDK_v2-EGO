// Backend-agnostic public contract check.
//
// Compiles the production C API into this offline executable and drives it with
// fake IBleBackend / IBleAdapter / IBlePeripheral implementations. No third-party
// fixture and no vendor builder is involved, so the same contract runs for the
// vendor and the native backends.
#include "../../src/bindings/c/OrbBleApi.cpp"
#include "PublicPlatformRoutingChecks.h"

#include <iostream>

int main() {
    try {
        PublicPlatformRoutingChecks::Run();
        std::cout << "All public platform routing checks passed (offline; no radio operations)." << std::endl;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << std::endl;
        return 1;
    }
}
