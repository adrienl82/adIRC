# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.21)

project(adIRC
    VERSION 0.1.0
    DESCRIPTION "A modern IRC client"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Network Sql Gui Qml Quick QuickControls2)
qt_standard_project_setup(REQUIRES 6.5)
if(QT_KNOWN_POLICY_QTP0004)
    qt_policy(SET QTP0004 NEW) # qmldir for QML files in subdirectories
endif()

include(GNUInstallDirs)

# Qt 6.8.3 links the AGL framework on macOS, but AGL was removed from the
# macOS 26 SDK (Xcode 26): "ld: framework 'AGL' not found". Nothing uses it,
# so drop it from Qt's OpenGL wrapper target.
if(APPLE AND TARGET WrapOpenGL::WrapOpenGL)
    get_target_property(_adirc_gl_libs WrapOpenGL::WrapOpenGL INTERFACE_LINK_LIBRARIES)
    if(_adirc_gl_libs)
        list(FILTER _adirc_gl_libs EXCLUDE REGEX "AGL")
        set_target_properties(WrapOpenGL::WrapOpenGL PROPERTIES INTERFACE_LINK_LIBRARIES "${_adirc_gl_libs}")
    endif()
endif()

option(ADIRC_BUILD_TESTS "Build the unit tests" ON)

# ---------------------------------------------------------------------------
# Core: IRC protocol, no GUI dependency (unit-testable)
# ---------------------------------------------------------------------------
add_library(adirc_core STATIC
    src/core/ircmessage.h        src/core/ircmessage.cpp
    src/core/ircconnection.h     src/core/ircconnection.cpp
    src/core/ircformatter.h      src/core/ircformatter.cpp
    src/core/logstore.h          src/core/logstore.cpp
    src/core/hexchatlog.h        src/core/hexchatlog.cpp
    src/core/ignorelist.h        src/core/ignorelist.cpp
    src/core/dcc.h               src/core/dcc.cpp
)
target_include_directories(adirc_core PUBLIC src/core)
target_link_libraries(adirc_core PUBLIC Qt6::Core Qt6::Network PRIVATE Qt6::Sql)

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
qt_add_executable(adirc
    src/app/main.cpp
    src/app/singleinstance.h src/app/singleinstance.cpp
)

set_source_files_properties(qml/Theme.qml qml/AppSettings.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(adirc
    URI AdIrc
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/Theme.qml
        qml/AppSettings.qml
        qml/AppAction.qml
        qml/AppButton.qml
        qml/AppMenu.qml
        qml/AppMenuBar.qml
        qml/AppMenuItem.qml
        qml/AppMenuSeparator.qml
        qml/AppSwitch.qml
        qml/AppTextArea.qml
        qml/AppTextField.qml
        qml/Sidebar.qml
        qml/BufferTabs.qml
        qml/BufferMenu.qml
        qml/TopicBar.qml
        qml/MessageView.qml
        qml/InputBar.qml
        qml/NickList.qml
        qml/SearchPanel.qml
        qml/ConnectDialog.qml
        qml/ServerDialog.qml
        qml/ConfirmDialog.qml
        qml/AboutDialog.qml
        qml/QuickSwitcher.qml
        qml/CompletionPopup.qml
        qml/EmojiPicker.qml
        qml/MemberMenu.qml
        qml/SettingAction.qml
        qml/ChannelListDialog.qml
        qml/PreferencesDialog.qml
        qml/TransfersPanel.qml
        qml/emoji.js
    SOURCES
        src/app/nickcolor.h
        src/app/messagemodel.h       src/app/messagemodel.cpp
        src/app/messagefilter.h      src/app/messagefilter.cpp
        src/app/userlistmodel.h      src/app/userlistmodel.cpp
        src/app/buffer.h             src/app/buffer.cpp
        src/app/ircsession.h         src/app/ircsession.cpp
        src/app/bufferlistmodel.h    src/app/bufferlistmodel.cpp
        src/app/messagelog.h         src/app/messagelog.cpp
        src/app/logsearch.h          src/app/logsearch.cpp
        src/app/clientcontroller.h   src/app/clientcontroller.cpp
        src/app/notifier.h           src/app/notifier.cpp
        src/app/channellistmodel.h   src/app/channellistmodel.cpp
        src/app/channellistfilter.h  src/app/channellistfilter.cpp
        src/app/dcctransfer.h        src/app/dcctransfer.cpp
        src/app/dccmanager.h         src/app/dccmanager.cpp
)

# The icon at the sizes the window, the taskbar and the system tray use
qt_add_resources(adirc "icons"
    PREFIX "/icons"
    BASE packaging/icons
    FILES
        packaging/icons/adirc-16.png
        packaging/icons/adirc-20.png
        packaging/icons/adirc-24.png
        packaging/icons/adirc-32.png
        packaging/icons/adirc-40.png
        packaging/icons/adirc-48.png
        packaging/icons/adirc-64.png
        packaging/icons/adirc-128.png
        packaging/icons/adirc-256.png
)

target_include_directories(adirc PRIVATE src/app)
target_compile_definitions(adirc PRIVATE ADIRC_VERSION="${PROJECT_VERSION}")
target_link_libraries(adirc PRIVATE
    adirc_core
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
)

# The notification sound (Notifier::playSound) and, on Windows, the icon and
# version information of adIRC.exe
if(WIN32)
    set(ADIRC_WINDOWS_ICON "${CMAKE_CURRENT_SOURCE_DIR}/packaging/windows/adirc.ico")
    configure_file(packaging/windows/adirc.rc.in "${CMAKE_CURRENT_BINARY_DIR}/adirc.rc" @ONLY)
    target_sources(adirc PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/adirc.rc")
    target_link_libraries(adirc PRIVATE winmm)
elseif(APPLE)
    target_link_libraries(adirc PRIVATE "-framework AudioToolbox")
endif()

set_target_properties(adirc PROPERTIES
    OUTPUT_NAME adIRC
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_BUNDLE_NAME adIRC
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.adirc
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
)

# ---------------------------------------------------------------------------
# Install / deployment
# ---------------------------------------------------------------------------
install(TARGETS adirc
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

if(WIN32 OR APPLE)
    # Copies Qt libraries, plugins and QML modules next to the app (windeployqt / macdeployqt)
    qt_generate_deploy_qml_app_script(TARGET adirc OUTPUT_SCRIPT deploy_script)
    install(SCRIPT ${deploy_script})
else()
    # On Linux the AppImage is produced by linuxdeploy (see the CI workflow)
    install(FILES packaging/linux/adirc.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/adirc.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(ADIRC_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
