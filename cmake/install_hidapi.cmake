# Some packages export the Windows backend directly as hidapi::hidapi.
if(TARGET hidapi::winapi)
    set(hidapi_target hidapi::winapi)
else()
    set(hidapi_target hidapi::hidapi)
endif()

get_target_property(hidapi_type ${hidapi_target} TYPE)
if(hidapi_type STREQUAL "SHARED_LIBRARY")
    install(IMPORTED_RUNTIME_ARTIFACTS ${hidapi_target} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
elseif(NOT hidapi_type STREQUAL "STATIC_LIBRARY")
    message(WARNING "Cannot determine hidapi linkage from ${hidapi_target}. If needed, copy hidapi.dll beside QontrolPanel.exe.")
endif()

if(EXISTS "${hidapi_DIR}/copyright")
    install(FILES "${hidapi_DIR}/copyright" DESTINATION licenses/hidapi)
else()
    message(WARNING "Missing ${hidapi_DIR}/copyright. Include the hidapi license separately before redistribution.")
endif()
