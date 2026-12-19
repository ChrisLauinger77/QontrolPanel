cmake_minimum_required(VERSION 3.30)

option(QONTROLPANEL_CORE_TESTS_ONLY "Build hardware-independent reliability tests" OFF)
if(QONTROLPANEL_CORE_TESTS_ONLY)
    project(QontrolPanelCoreTests LANGUAGES CXX)
    include(CTest)
    add_subdirectory(tests)
    return()
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Use an out-of-source build directory.")
endif()

if(WIN32 AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(CMAKE_TOOLCHAIN_FILE "c:/vcpkg/scripts/buildsystems/vcpkg.cmake"
        CACHE STRING "Vcpkg toolchain file")
endif()

project(QontrolPanel VERSION 2.11.1 LANGUAGES C CXX)

if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "Installation directory" FORCE)
endif()
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(QT_QML_GENERATE_QMLLS_INI ON)
set(CMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders TRUE)

find_package(Qt6 REQUIRED COMPONENTS
    Core
    Gui
    Qml
    Quick
    Widgets
    LinguistTools
    Network
)

find_package(hidapi CONFIG REQUIRED)

qt_standard_project_setup(REQUIRES 6.9)

set(HEADSETCONTROL_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/dependencies/headsetcontrol")
if(NOT EXISTS "${HEADSETCONTROL_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "HeadsetControl submodule is missing. Run 'git submodule update --init --recursive'.")
endif()

# Upstream generates lib/version.h in its source directory. Build a disposable
# copy so configuration never writes into the pinned, read-only submodule.
find_package(Git REQUIRED)
execute_process(COMMAND "${GIT_EXECUTABLE}" describe --tags --always
    WORKING_DIRECTORY "${HEADSETCONTROL_SOURCE_DIR}"
    OUTPUT_VARIABLE HEADSETCONTROL_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY)
set(HEADSETCONTROL_BUILD_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/headsetcontrol-source")
file(REMOVE_RECURSE "${HEADSETCONTROL_BUILD_SOURCE}")
file(COPY "${HEADSETCONTROL_SOURCE_DIR}/" DESTINATION "${HEADSETCONTROL_BUILD_SOURCE}"
    PATTERN ".git" EXCLUDE PATTERN "build*" EXCLUDE)
# HeadsetControl's Findhidapi module otherwise links a raw library path and
# misses the static target's HID_API_NO_EXPORT_DEFINE usage requirement.
set(HIDAPI_LIBRARY hidapi::hidapi)
add_subdirectory("${HEADSETCONTROL_BUILD_SOURCE}" "${CMAKE_CURRENT_BINARY_DIR}/headsetcontrol" EXCLUDE_FROM_ALL)

if(MSVC AND TARGET headsetcontrol_lib)
    set_target_properties(headsetcontrol_lib PROPERTIES
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    )
endif()

include(cmake/languages.cmake)

set(SOURCES
    src/nativeimage.cpp
    src/jsonstore.cpp
    src/workerthreads.cpp
    src/audiomanager.cpp
    src/audiobridge.cpp
    src/audiomodels.cpp
    src/panelengine.cpp
    src/startupshortcutbridge.cpp
    src/utils.cpp
    src/main.cpp
    src/mediasessionmanager.cpp
    src/windowfocusmanager.cpp
    src/updater.cpp
    src/headsetcontrolmonitor.cpp
    src/headsetcontrolbridge.cpp
    src/monitormanager.cpp
    src/monitormanagerimpl.cpp
    src/logmanager.cpp
    src/usersettings.cpp
    src/mediasessionbridge.cpp
    src/powerbridge.cpp
    src/languagebridge.cpp
    src/keyboardshortcutmanager.cpp
    src/trayiconprovider.cpp
    src/traymenu.cpp
    src/windowsbackdrop.cpp
    src/windowchrome.cpp
)

set(HEADERS
    include/nativeimage.h
    include/sessionindices.h
    include/applicationidentity.h
    include/backgroundmutetracker.h
    include/audiotypes.h
    include/replybatch.h
    include/jsonstore.h
    include/nightlightdata.h
    include/workerthreads.h
    include/audiomanager.h
    include/audiobridge.h
    include/audiomodels.h
    include/policyconfig.h
    include/panelengine.h
    include/startupshortcutbridge.h
    include/utils.h
    include/mediasessionmanager.h
    include/windowfocusmanager.h
    include/updater.h
    include/headsetcontrolmonitor.h
    include/headsetcontrolbridge.h
    include/headsetequalizer.h
    include/monitormanager.h
    include/monitormanagerimpl.h
    include/logmanager.h
    include/usersettings.h
    include/mediasessionbridge.h
    include/powerbridge.h
    include/languagebridge.h
    include/keyboardshortcutmanager.h
    include/trayiconprovider.h
    include/traymenu.h
    include/windowsbackdrop.h
    include/windowchrome.h
)

# Get git commit hash
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(
        COMMAND ${GIT_EXECUTABLE} rev-parse --short HEAD
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE GIT_COMMIT_HASH
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
else()
    set(GIT_COMMIT_HASH "unknown")
endif()

string(TIMESTAMP BUILD_TIMESTAMP "%Y-%m-%d %H:%M:%S UTC" UTC)

# Generate version header
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/version.h"
)

# Generate languages header
set(LANGUAGE_DATA "")
foreach(LANG_INFO ${SUPPORTED_LANGUAGES})
    string(REPLACE "|" ";" LANG_LIST "${LANG_INFO}")
    list(GET LANG_LIST 0 CODE)
    list(GET LANG_LIST 1 ENGLISH_NAME)
    list(GET LANG_LIST 2 NATIVE_NAME)

    string(APPEND LANGUAGE_DATA "        {\"${CODE}\", \"${ENGLISH_NAME}\", \"${NATIVE_NAME}\"},\n")
endforeach()

# Remove trailing comma and newline
string(REGEX REPLACE ",\n$" "\n" LANGUAGE_DATA "${LANGUAGE_DATA}")

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/languages.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/languages.h"
    @ONLY
)

# Configure Windows metadata
set(APP_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/icon.ico")
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/windows_metadata.rc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/windows_metadata.rc"
    @ONLY
)

qt_add_executable(QontrolPanel WIN32
    ${SOURCES}
    ${HEADERS}
    resources/icons/icons.qrc
    resources/sounds/sounds.qrc
    "${CMAKE_CURRENT_BINARY_DIR}/windows_metadata.rc"
)

set(QML_FILES
    qml/Main.qml
    qml/PowerMenu.qml
    qml/PowerConfirmationWindow.qml
    qml/SettingsWindow.qml

    qml/MediaFlyoutContent.qml
    qml/MainMediaWindow.qml
    qml/IntroWindow.qml
    qml/DonatePopup.qml
    qml/ConfirmPowerActionDialog.qml
    qml/SystemTray.qml
    qml/ChatMixNotification.qml
    qml/MediaOverlay.qml
    qml/ExecutableRenameContextMenu.qml
    qml/ExecutableRenameDialog.qml
    qml/PanelSpacer.qml
    qml/PanelFooter.qml
    qml/Common/ApplicationsListView.qml
    qml/Common/NFToolButton.qml
    qml/Common/NFSlider.qml
    qml/Common/NFButton.qml
    qml/Common/DevicesListView.qml
    qml/Common/Card.qml
    qml/Common/LabeledSwitch.qml
    qml/Common/ProgressSlider.qml
    qml/Common/CustomComboBox.qml
    qml/Common/CustomScrollView.qml

    qml/SettingsPane/AppearancePane.qml
    qml/SettingsPane/ComponentsPane.qml
    qml/SettingsPane/GeneralPane.qml
    qml/SettingsPane/LanguagePane.qml
    qml/SettingsPane/UpdatePane.qml
    qml/SettingsPane/CommAppsPane.qml
    qml/SettingsPane/ShortcutsPane.qml
    qml/SettingsPane/AppHotkeysPane.qml
    qml/SettingsPane/HeadsetControlPane.qml
    qml/SettingsPane/DebugPane.qml
    qml/SettingsPane/DeviceRenamingPane.qml
    qml/SettingsPane/MediaOverlayPane.qml
    qml/Debug/DebugRectangle.qml
)

set(QML_SINGLETONS
    qml/Singletons/HeadsetBattery.qml
    qml/Singletons/Constants.qml
    qml/Singletons/Context.qml
    qml/Singletons/LogBridge.qml
)

set_source_files_properties(${QML_SINGLETONS}
    PROPERTIES QT_QML_SINGLETON_TYPE TRUE
)

qt_add_qml_module(QontrolPanel
    URI ChrisLauinger77.QontrolPanel
    VERSION 1.0
    QML_FILES ${QML_FILES} ${QML_SINGLETONS}
)

target_include_directories(QontrolPanel PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(QontrolPanel PRIVATE
    Qt::Core
    Qt::Gui
    Qt::Qml
    Qt::Quick
    Qt::Widgets
    Qt::Network
    headsetcontrol_lib
    hidapi::hidapi
    Gdi32
    Winmm
    WindowsApp
    Netapi32
    PowrProf
    Dxva2
    Wbemuuid
    Version
    Shell32
    Dwmapi
)

target_compile_definitions(QontrolPanel PRIVATE
    UNICODE
    WINRT_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

get_ts_files(TS_FILES ${CMAKE_PROJECT_NAME})
get_qm_files(QM_FILES ${CMAKE_PROJECT_NAME})

qt_add_translations(${CMAKE_PROJECT_NAME}
    TS_FILES ${TS_FILES}
    QM_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/i18n/
    LUPDATE_OPTIONS -locations none -no-obsolete
)

# Translation extraction is explicit: cmake --build build --target update_translations

install(TARGETS QontrolPanel
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(WIN32)
    # Stock vcpkg installations can still use a shared Windows backend.
    get_target_property(hidapi_type hidapi::winapi TYPE)
    if(hidapi_type STREQUAL "SHARED_LIBRARY")
        install(IMPORTED_RUNTIME_ARTIFACTS hidapi::winapi RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
    install(FILES "${hidapi_DIR}/copyright" DESTINATION licenses/hidapi)
endif()

qt_generate_deploy_qml_app_script(
    TARGET QontrolPanel
    OUTPUT_SCRIPT deploy_script
    NO_TRANSLATIONS
    DEPLOY_TOOL_OPTIONS --no-compiler-runtime --no-system-dxc-compiler --no-system-d3d-compiler --skip-plugin-types designer,iconengines,qmllint,generic,networkinformation,help,qmltooling,sqldrivers,qmlls
)
install(SCRIPT ${deploy_script})

install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_BINDIR}/i18n)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
