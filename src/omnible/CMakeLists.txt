# OmniBle property and recording logic is compiled into the existing OmniBle
# target. The SDK's device and protocol sources remain unchanged.
set(OB_OMNIBLE_PROPERTY_HEADERS
    "${CMAKE_CURRENT_LIST_DIR}/OmniBlePropertyProtocol.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/OmniBleVendorDataPort.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/OmniBlePropertyExecutor.hpp"
    "${CMAKE_CURRENT_LIST_DIR}/OmniBlePropertyService.hpp")

set(OB_OMNIBLE_PROPERTY_SOURCES
    "${CMAKE_CURRENT_LIST_DIR}/OmniBlePropertyProtocol.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/OmniBlePropertyService.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/OmniBlePropertyExecutor.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/OmniBleVendorDataPort.cpp")
