# Windows native backend. Self-developed code at OMNIBLE_CXX_STANDARD (C++11).
# Uses WRL plus the raw WinRT ABI headers; C++/WinRT is never included here
# because winrt/base.h requires C++17.
target_sources(omnible_platform PRIVATE
    WindowsBackend.cpp
    WindowsPeripheral.cpp
    MtaExecutor.cpp
    WinRtSupport.cpp)
target_link_libraries(omnible_platform PRIVATE windowsapp)