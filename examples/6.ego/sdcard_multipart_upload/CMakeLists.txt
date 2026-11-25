# Copyright (c) Orbbec Inc. All Rights Reserved.
# Licensed under the MIT License.

set(sample_target ob_ego_sdcard_multipart_upload)
set(cos_helper "${CMAKE_CURRENT_SOURCE_DIR}/cos_multipart_helper.py")
set(test_script "${CMAKE_CURRENT_SOURCE_DIR}/run_sdcard_multipart_test.py")
set(test_config "${CMAKE_CURRENT_SOURCE_DIR}/sdcard_multipart_test.json")
find_package(Threads REQUIRED)

add_executable(${sample_target}
    ego_sdcard_multipart_upload.cpp CosPythonBridge.cpp CosPythonBridge.hpp "${cos_helper}" README.md)
target_link_libraries(${sample_target} PRIVATE ob::${OB_SDK_LIB_NAME} Threads::Threads)
target_compile_definitions(${sample_target} PRIVATE OB_COS_HELPER_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(${sample_target} PROPERTIES FOLDER "examples")
if(CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    configure_file("${cos_helper}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/cos_multipart_helper.py" COPYONLY)
endif()
add_custom_command(TARGET ${sample_target} POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${cos_helper}" "$<TARGET_FILE_DIR:${sample_target}>/cos_multipart_helper.py"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${test_script}" "$<TARGET_FILE_DIR:${sample_target}>/run_sdcard_multipart_test.py"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${test_config}" "$<TARGET_FILE_DIR:${sample_target}>/sdcard_multipart_test.json"
    VERBATIM)
if(MSVC)
    set_target_properties(${sample_target} PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
endif()
install(TARGETS ${sample_target} RUNTIME DESTINATION bin)
install(FILES "${cos_helper}" DESTINATION bin)
install(FILES "${test_script}" "${test_config}" DESTINATION bin)
