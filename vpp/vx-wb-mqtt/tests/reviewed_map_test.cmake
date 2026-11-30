# The map compiled into HELLO must be the exact file used by the supervisor.
# Exercise configuration (no compilation) against real reviewed ABI inputs.
file(MAKE_DIRECTORY "${VX_TEST_DIR}")
configure_file("${VX_MAP}" "${VX_TEST_DIR}/changed-map.json" COPYONLY)
file(APPEND "${VX_TEST_DIR}/changed-map.json" "\n")
file(REMOVE "${VX_TEST_DIR}/missing-map.json")

foreach(scenario IN ITEMS valid changed missing)
    if(scenario STREQUAL "valid")
        set(input_map "${VX_MAP}")
    else()
        set(input_map "${VX_TEST_DIR}/${scenario}-map.json")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" -S "${VX_SOURCE}"
        -B "${VX_TEST_DIR}/${scenario}" -G "${VX_GENERATOR}"
        "-DCMAKE_MAKE_PROGRAM=${VX_MAKE_PROGRAM}"
        "-DCMAKE_C_COMPILER=${VX_C_COMPILER}"
        "-DVX_AHU_GENERATED_ABI_HEADER=${VX_ABI_HEADER}"
        "-DVX_AHU_IO_MAP_FILE=${input_map}"
        "-DVX_G1_RUNTIME_SHA=${VX_RUNTIME_SHA}" -DBUILD_TESTING=OFF
        RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(scenario STREQUAL "valid")
        if(NOT status EQUAL 0)
            message(FATAL_ERROR "Reviewed map failed configuration: ${output}\n${error}")
        endif()
        file(SHA256 "${VX_TEST_DIR}/${scenario}/reviewed-ahu/io-map.json" actual)
        file(SHA256 "${VX_MAP}" expected)
        if(NOT actual STREQUAL expected)
            message(FATAL_ERROR "Configured map differs from supervisor input")
        endif()
    elseif(status EQUAL 0)
        message(FATAL_ERROR "${scenario} map was accepted")
    elseif(scenario STREQUAL "changed" AND NOT error MATCHES "AHU ABI source SHA256 mismatch")
        message(FATAL_ERROR "Changed map failed for an unrelated reason: ${output}\n${error}")
    elseif(scenario STREQUAL "missing" AND NOT error MATCHES "Set VX_AHU_IO_MAP_FILE")
        message(FATAL_ERROR "Missing map failed for an unrelated reason: ${output}\n${error}")
    endif()
endforeach()
