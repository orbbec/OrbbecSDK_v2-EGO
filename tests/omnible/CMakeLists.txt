# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.

if(TARGET OmniBle::OmniBle AND NOT CMAKE_CROSSCOMPILING)
    add_executable(ob_omnible_c_abi
        c_abi_checks.c)
    target_link_libraries(ob_omnible_c_abi PRIVATE OmniBle::OmniBle)
    set_target_properties(ob_omnible_c_abi PROPERTIES FOLDER "tests")

    if(WIN32)
        # The ABI checks compare compile-time constants at runtime.
        if(MSVC)
            target_compile_options(ob_omnible_c_abi PRIVATE /wd4127)
        endif()
        add_custom_command(TARGET ob_omnible_c_abi POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:OmniBle>"
                "$<TARGET_FILE_DIR:ob_omnible_c_abi>")
    endif()

    add_test(NAME ob_omnible_c_abi COMMAND ob_omnible_c_abi)
    set_tests_properties(ob_omnible_c_abi PROPERTIES
        LABELS "unit;omnible"
        TIMEOUT 20)

    add_executable(ob_omnible_cpp_api cpp_api_checks.cpp)
    target_link_libraries(ob_omnible_cpp_api PRIVATE OmniBle::OmniBle)
    set_target_properties(ob_omnible_cpp_api PROPERTIES
        CXX_STANDARD 11
        CXX_STANDARD_REQUIRED ON
        FOLDER "tests")
    if(WIN32)
        add_custom_command(TARGET ob_omnible_cpp_api POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:OmniBle>"
                "$<TARGET_FILE_DIR:ob_omnible_cpp_api>")
    endif()
    add_test(NAME ob_omnible_cpp_api COMMAND ob_omnible_cpp_api)
    set_tests_properties(ob_omnible_cpp_api PROPERTIES
        LABELS "unit;omnible"
        TIMEOUT 20)
endif()
