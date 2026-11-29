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
copy_reviewed_ahu_source("${VX_AHU_GENERATED_ABI_HEADER}" "${reviewed_dir}/vx_ahu_abi.h"
    af6fe1fa352a18c8e659445216fd10f21a5f079184863726786f64d238546d9f)
copy_reviewed_ahu_source("${ahu_abi_dir}/native/input_batch.h" "${reviewed_dir}/input_batch.h"
    7673d6f897e496677b7e03aeb044babaab187eb60c20d80936a5caa860ecb030)
copy_reviewed_ahu_source("${ahu_abi_dir}/native/input_batch.c" "${reviewed_dir}/input_batch.c"
    0aa6d15c8cfc9d59e7a499ed8215e274eccd889bc5d4a2fd4a089f2ff96c6974)

set(runtime_root "${CMAKE_CURRENT_SOURCE_DIR}/../..")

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

add_library(vx-wb-mqtt MODULE plugin.c)
target_link_libraries(vx-wb-mqtt PRIVATE vx-wb-output-image vx-wb-program-locations)
target_compile_options(vx-wb-mqtt PRIVATE -Wall -Wextra -Werror -Wpedantic)
set_target_properties(vx-wb-mqtt PROPERTIES PREFIX "")

include(CTest)
if(BUILD_TESTING)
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
