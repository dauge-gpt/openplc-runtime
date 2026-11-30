cmake_minimum_required(VERSION 3.16)
project(VxWirenboardMqttVpp C)

set(VX_AHU_GENERATED_ABI_HEADER "" CACHE FILEPATH "Generated ABI header from the reviewed AHU checkout")
if(NOT EXISTS "${VX_AHU_GENERATED_ABI_HEADER}")
    message(FATAL_ERROR "Set VX_AHU_GENERATED_ABI_HEADER to the reviewed AHU generated header")
endif()

function(copy_reviewed_ahu_source source destination expected)
    configure_file("${source}" "${destination}" COPYONLY)
    file(SHA256 "${destination}" actual)
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "AHU ABI source SHA256 mismatch for ${source}: ${actual}")
    endif()
endfunction()

set(reviewed_dir "${CMAKE_CURRENT_BINARY_DIR}/reviewed-ahu")
get_filename_component(generated_dir "${VX_AHU_GENERATED_ABI_HEADER}" DIRECTORY)
get_filename_component(ahu_abi_dir "${generated_dir}/.." ABSOLUTE)
set(VX_AHU_IO_MAP_FILE "${ahu_abi_dir}/../data/io-map.json" CACHE FILEPATH
    "Exact reviewed AHU I/O map used by the supervisor")
if(NOT EXISTS "${VX_AHU_IO_MAP_FILE}")
    message(FATAL_ERROR "Set VX_AHU_IO_MAP_FILE to the reviewed AHU migration/data/io-map.json")
endif()
copy_reviewed_ahu_source("${VX_AHU_IO_MAP_FILE}" "${reviewed_dir}/io-map.json"
    036d3b001662a90215c7e998b88b87005faff5fc523b3ab9dadd73fddd79f90d)
file(SHA256 "${reviewed_dir}/io-map.json" VX_G1_MAP_SHA256)
copy_reviewed_ahu_source("${VX_AHU_GENERATED_ABI_HEADER}" "${reviewed_dir}/vx_ahu_abi.h"
    af6fe1fa352a18c8e659445216fd10f21a5f079184863726786f64d238546d9f)
copy_reviewed_ahu_source("${ahu_abi_dir}/native/input_batch.h" "${reviewed_dir}/input_batch.h"
    7673d6f897e496677b7e03aeb044babaab187eb60c20d80936a5caa860ecb030)
copy_reviewed_ahu_source("${ahu_abi_dir}/native/input_batch.c" "${reviewed_dir}/input_batch.c"
    0aa6d15c8cfc9d59e7a499ed8215e274eccd889bc5d4a2fd4a089f2ff96c6974)

set(runtime_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(VX_G1_RUNTIME_SHA "" CACHE STRING "Exact source commit, required for an exported source archive")
if(NOT VX_G1_RUNTIME_SHA)
    execute_process(COMMAND git rev-parse HEAD WORKING_DIRECTORY "${runtime_root}"
        OUTPUT_VARIABLE VX_G1_RUNTIME_SHA OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE git_status)
    if(NOT git_status EQUAL 0)
        message(FATAL_ERROR "Set VX_G1_RUNTIME_SHA for an exported source archive")
    endif()
endif()
string(LENGTH "${VX_G1_RUNTIME_SHA}" runtime_sha_length)
if(NOT runtime_sha_length EQUAL 40 OR NOT VX_G1_RUNTIME_SHA MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "VX_G1_RUNTIME_SHA must be the full 40-character reviewed source commit")
endif()
find_package(Threads REQUIRED)

add_library(vx-wb-output-image STATIC output_image.c)
target_include_directories(vx-wb-output-image PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${runtime_root}/core/src/drivers"
    "${reviewed_dir}")
target_compile_features(vx-wb-output-image PUBLIC c_std_11)
target_compile_options(vx-wb-output-image PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_target_properties(vx-wb-output-image PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(vx-wb-input-image STATIC input_image.c "${reviewed_dir}/input_batch.c")
target_include_directories(vx-wb-input-image PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${runtime_root}/core/src/plc_app"
    "${reviewed_dir}")
target_compile_features(vx-wb-input-image PUBLIC c_std_11)
target_compile_options(vx-wb-input-image PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_target_properties(vx-wb-input-image PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(vx-wb-program-locations STATIC program_locations.c)
target_include_directories(vx-wb-program-locations PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${runtime_root}/core/src/plc_app"
    "${reviewed_dir}")
target_compile_features(vx-wb-program-locations PUBLIC c_std_11)
target_compile_options(vx-wb-program-locations PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_target_properties(vx-wb-program-locations PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(vx-wb-g1-session STATIC g1_session.c "${runtime_root}/core/src/drivers/plugins/native/cjson/cJSON.c")
target_include_directories(vx-wb-g1-session PRIVATE "${runtime_root}/core/src/drivers/plugins/native/cjson")
target_link_libraries(vx-wb-g1-session PUBLIC vx-wb-input-image vx-wb-output-image Threads::Threads)
target_compile_definitions(vx-wb-g1-session PRIVATE
    VX_G1_RUNTIME_SHA="${VX_G1_RUNTIME_SHA}"
    VX_G1_MAP_SHA256="${VX_G1_MAP_SHA256}")
target_compile_options(vx-wb-g1-session PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_target_properties(vx-wb-g1-session PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(vx-wb-mqtt MODULE plugin.c)
target_link_libraries(vx-wb-mqtt PRIVATE vx-wb-g1-session vx-wb-program-locations)
target_compile_options(vx-wb-mqtt PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_target_properties(vx-wb-mqtt PROPERTIES PREFIX "")

include(CTest)
if(BUILD_TESTING)
    add_test(NAME vx-wb-reviewed-map COMMAND "${CMAKE_COMMAND}"
        "-DVX_SOURCE=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DVX_ABI_HEADER=${VX_AHU_GENERATED_ABI_HEADER}"
        "-DVX_MAP=${VX_AHU_IO_MAP_FILE}"
        "-DVX_RUNTIME_SHA=${VX_G1_RUNTIME_SHA}"
        "-DVX_TEST_DIR=${CMAKE_CURRENT_BINARY_DIR}/map-pin-test"
        "-DVX_C_COMPILER=${CMAKE_C_COMPILER}"
        "-DVX_GENERATOR=${CMAKE_GENERATOR}"
        "-DVX_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/tests/reviewed_map_test.cmake")

    add_executable(vx-wb-g1-codec-test tests/g1_codec_test.c "${runtime_root}/core/src/drivers/plugins/native/cjson/cJSON.c")
    target_link_libraries(vx-wb-g1-codec-test PRIVATE vx-wb-input-image vx-wb-output-image Threads::Threads)
    target_include_directories(vx-wb-g1-codec-test PRIVATE "${runtime_root}/core/src/drivers/plugins/native/cjson")
    target_compile_definitions(vx-wb-g1-codec-test PRIVATE
        VX_G1_RUNTIME_SHA="${VX_G1_RUNTIME_SHA}"
        VX_G1_MAP_SHA256="${VX_G1_MAP_SHA256}")
    target_compile_options(vx-wb-g1-codec-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-g1-codec COMMAND vx-wb-g1-codec-test)

    add_executable(vx-wb-g1-input-queue-test tests/g1_input_queue_test.c "${runtime_root}/core/src/drivers/plugins/native/cjson/cJSON.c")
    target_link_libraries(vx-wb-g1-input-queue-test PRIVATE vx-wb-input-image vx-wb-output-image Threads::Threads)
    target_include_directories(vx-wb-g1-input-queue-test PRIVATE "${runtime_root}/core/src/drivers/plugins/native/cjson")
    target_compile_definitions(vx-wb-g1-input-queue-test PRIVATE
        VX_G1_RUNTIME_SHA="${VX_G1_RUNTIME_SHA}"
        VX_G1_MAP_SHA256="${VX_G1_MAP_SHA256}")
    target_compile_options(vx-wb-g1-input-queue-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-g1-input-queue COMMAND vx-wb-g1-input-queue-test)

    add_executable(vx-wb-g1-session-test tests/g1_session_test.c)
    target_link_libraries(vx-wb-g1-session-test PRIVATE vx-wb-g1-session)
    target_include_directories(vx-wb-g1-session-test PRIVATE "${runtime_root}/core/src/drivers/plugins/native/cjson")
    target_compile_options(vx-wb-g1-session-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-g1-session COMMAND vx-wb-g1-session-test)

    add_executable(vx-wb-output-image-test tests/output_image_test.c)
    target_link_libraries(vx-wb-output-image-test PRIVATE vx-wb-output-image)
    target_compile_options(vx-wb-output-image-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-output-image COMMAND vx-wb-output-image-test)

    add_executable(vx-wb-input-image-test tests/input_image_test.c)
    target_link_libraries(vx-wb-input-image-test PRIVATE vx-wb-input-image)
    target_compile_options(vx-wb-input-image-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-input-image COMMAND vx-wb-input-image-test)

    add_executable(vx-wb-program-locations-test tests/program_locations_test.c)
    target_link_libraries(vx-wb-program-locations-test PRIVATE vx-wb-program-locations)
    target_compile_options(vx-wb-program-locations-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-program-locations COMMAND vx-wb-program-locations-test)

    add_executable(vx-wb-plugin-sdk-test tests/plugin_sdk_test.c)
    target_link_libraries(vx-wb-plugin-sdk-test PRIVATE ${CMAKE_DL_LIBS})
    target_include_directories(vx-wb-plugin-sdk-test PRIVATE "${runtime_root}/core/src/drivers" "${reviewed_dir}")
    target_compile_features(vx-wb-plugin-sdk-test PRIVATE c_std_11)
    target_compile_options(vx-wb-plugin-sdk-test PRIVATE -Wall -Wextra -Werror -Wpedantic)
    add_test(NAME vx-wb-plugin-sdk COMMAND vx-wb-plugin-sdk-test $<TARGET_FILE:vx-wb-mqtt>)
endif()
