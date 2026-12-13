# FLICK exposes ImGui declarations through its public API. No runtime import library is linked.
set(TDM_LEAN_HEADERS "${CMAKE_CURRENT_BINARY_DIR}/lean-headers" CACHE PATH "Directory for pinned FLICK and ImGui headers")

function(tdm_lean_header path name hash)
    set(header "${TDM_LEAN_HEADERS}/${name}")
    if(EXISTS "${header}")
        file(SHA256 "${header}" actual)
        if(NOT actual STREQUAL hash)
            message(FATAL_ERROR "Unexpected ${name} in TDM_LEAN_HEADERS. Use an empty directory or the pinned headers.")
        endif()
    else()
        file(DOWNLOAD "https://raw.githubusercontent.com/${path}/${name}" "${header}"
            EXPECTED_HASH "SHA256=${hash}" TLS_VERIFY ON TIMEOUT 60)
    endif()
endfunction()

tdm_lean_header(Fuzzlesz/FUCK_API/3dbdd08ef23d7cd4fbabb483de676def9fa68e82 FUCK_API.h
    77b849f4bdbe2d9bf97cce9727ff814c7fd0d2264af340399a87f3ca84ec7a9e)
tdm_lean_header(ocornut/imgui/v1.92.8 imgui.h
    12790cf3bd0a074893c74f6707fe4169038b42ed5e04c71e7e4bf5030fa1f0ba)
tdm_lean_header(ocornut/imgui/v1.92.8 imconfig.h
    1353bfa59da16eec481723fd4e5d910356f0406b79e3c4142e0c9867bafffab5)
target_include_directories("${PROJECT_NAME}" SYSTEM PRIVATE "${TDM_LEAN_HEADERS}")
