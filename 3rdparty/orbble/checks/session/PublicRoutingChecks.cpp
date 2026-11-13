// Backend-agnostic public contract check.
//
// Compiles the production C API into this offline executable and drives it with
// fake IBleBackend / IBleAdapter / IBlePeripheral implementations. No third-party
// third-party fixture is involved, so the same contract runs for every backend.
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
