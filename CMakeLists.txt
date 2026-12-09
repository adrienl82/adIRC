# SPDX-License-Identifier: GPL-3.0-or-later
cmake_minimum_required(VERSION 3.21)

project(adIRC
    VERSION 0.1.0
    DESCRIPTION "A modern IRC client"
    LANGUAGES CXX)

# The spell checker of macOS is reached in Objective-C++ (SpellBackend)
if(APPLE)
    enable_language(OBJCXX)
endif()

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
    src/core/textencoding.h      src/core/textencoding.cpp
    src/core/ircurl.h            src/core/ircurl.cpp
    src/core/stspolicies.h       src/core/stspolicies.cpp
    src/core/aliases.h           src/core/aliases.cpp
    src/core/ircconnection.h     src/core/ircconnection.cpp
    src/core/ircformatter.h      src/core/ircformatter.cpp
    src/core/logstore.h          src/core/logstore.cpp
    src/core/hexchatlog.h        src/core/hexchatlog.cpp
    src/core/clientconfig.h      src/core/clientconfig.cpp
    src/core/hexchatconfig.h     src/core/hexchatconfig.cpp
    src/core/irssiconfig.h       src/core/irssiconfig.cpp
    src/core/weechatconfig.h     src/core/weechatconfig.cpp
    src/core/konversationconfig.h src/core/konversationconfig.cpp
    src/core/xchatconfig.h       src/core/xchatconfig.cpp
    src/core/kvircconfig.h       src/core/kvircconfig.cpp
    src/core/mircconfig.h        src/core/mircconfig.cpp
    src/core/ignorelist.h        src/core/ignorelist.cpp
    src/core/highlighter.h       src/core/highlighter.cpp
    src/core/dcc.h               src/core/dcc.cpp
    src/core/clientcertificate.h src/core/clientcertificate.cpp
    src/core/whois.h             src/core/whois.cpp
    src/core/channelmodes.h      src/core/channelmodes.cpp
    src/core/netsplit.h          src/core/netsplit.cpp
    src/core/scram.h             src/core/scram.cpp
    src/core/typing.h            src/core/typing.cpp
    src/core/away.h              src/core/away.cpp
    src/core/logexport.h         src/core/logexport.cpp
    src/core/spelltext.h         src/core/spelltext.cpp
    src/core/bouncer.h           src/core/bouncer.cpp
)
target_include_directories(adirc_core PUBLIC src/core)
target_link_libraries(adirc_core PUBLIC Qt6::Core Qt6::Network PRIVATE Qt6::Sql)

# ---------------------------------------------------------------------------
# QtKeychain (BSD-3-Clause): the passwords in the system's keychain, that is
# Windows Credential Manager, the macOS Keychain, or the Secret Service and
# KWallet on Linux. Downloaded at configure time (FETCHCONTENT_SOURCE_DIR_QTKEYCHAIN
# points to a copy instead), built as a static library, not installed.
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(qtkeychain
    URL https://github.com/frankosterfeld/qtkeychain/archive/refs/tags/0.18.0.tar.gz
    URL_HASH SHA256=837af59f2b950760a73eff81ccae817f7d3051183b447438dc610bb984a41691
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    # Only downloaded: added below, without its install rules
    SOURCE_SUBDIR none)
FetchContent_MakeAvailable(qtkeychain)

function(adirc_add_qtkeychain)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TRANSLATIONS OFF)
    set(BUILD_TESTING OFF)
    set(BUILD_TEST_APPLICATION OFF)
    set(BUILD_QTQUICK_DEMO OFF)
    if(UNIX AND NOT APPLE)
        # libsecret: GNOME Keyring and the other Secret Services. KWallet is
        # reached through D-Bus without it.
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(ADIRC_LIBSECRET QUIET libsecret-1>=0.18.0)
        endif()
        if(NOT ADIRC_LIBSECRET_FOUND)
            message(WARNING "libsecret-1 not found (libsecret-1-dev): the passwords can only go to KWallet")
            set(LIBSECRET_SUPPORT OFF)
        endif()
    endif()
    add_subdirectory(${qtkeychain_SOURCE_DIR} ${qtkeychain_BINARY_DIR} EXCLUDE_FROM_ALL)
endfunction()
adirc_add_qtkeychain()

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
        qml/PasswordField.qml
        qml/Sidebar.qml
        qml/BufferTabs.qml
        qml/BufferMenu.qml
        qml/TopicBar.qml
        qml/MessageView.qml
        qml/InputBar.qml
        qml/NickList.qml
        qml/SearchPanel.qml
        qml/SendLinesDialog.qml
        qml/MentionsPanel.qml
        qml/LinksPanel.qml
        qml/AwayRecap.qml
        qml/ExportDialog.qml
        qml/LogHit.qml
        qml/LogContext.qml
        qml/ConnectDialog.qml
        qml/ServerDialog.qml
        qml/BouncerNetworkDialog.qml
        qml/AccountDialog.qml
        qml/ConversationWindow.qml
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
        qml/CertificateDialog.qml
        qml/FriendsDialog.qml
        qml/FormatPopup.qml
        qml/WhoisDialog.qml
        qml/ImportDialog.qml
        qml/LinkPreview.qml
        qml/ChannelDialog.qml
        qml/ProxyFields.qml
        qml/emoji.js
    SOURCES
        src/app/nickcolor.h
        src/app/messagemodel.h       src/app/messagemodel.cpp
        src/app/messagefilter.h      src/app/messagefilter.cpp
        src/app/userlistmodel.h      src/app/userlistmodel.cpp
        src/app/membersortmodel.h    src/app/membersortmodel.cpp
        src/app/buffer.h             src/app/buffer.cpp
        src/app/ircsession.h         src/app/ircsession.cpp
        src/app/bufferlistmodel.h    src/app/bufferlistmodel.cpp
        src/app/messagelog.h         src/app/messagelog.cpp
        src/app/logsearch.h          src/app/logsearch.cpp
        src/app/loglinelist.h        src/app/loglinelist.cpp
        src/app/mentionlist.h        src/app/mentionlist.cpp
        src/app/linklist.h           src/app/linklist.cpp
        src/app/clientcontroller.h   src/app/clientcontroller.cpp
        src/app/notifier.h           src/app/notifier.cpp
        src/app/announcer.h          src/app/announcer.cpp
        src/app/channellistmodel.h   src/app/channellistmodel.cpp
        src/app/channellistfilter.h  src/app/channellistfilter.cpp
        src/app/dcctransfer.h        src/app/dcctransfer.cpp
        src/app/dccmanager.h         src/app/dccmanager.cpp
        src/app/desktop.h            src/app/desktop.cpp
        src/app/linkhandler.h        src/app/linkhandler.cpp
        src/app/secretstore.h        src/app/secretstore.cpp
        src/app/serversecrets.h      src/app/serversecrets.cpp
        src/app/certificateinfo.h    src/app/certificateinfo.cpp
        src/app/inputformatter.h     src/app/inputformatter.cpp
        src/app/language.h           src/app/language.cpp
        src/app/manual.h             src/app/manual.cpp
        src/app/mentionbadge.h       src/app/mentionbadge.cpp
        src/app/linkpreviewer.h      src/app/linkpreviewer.cpp
        src/app/masklistmodel.h      src/app/masklistmodel.cpp
        src/app/scriptmanager.h      src/app/scriptmanager.cpp
        src/app/idlemonitor.h        src/app/idlemonitor.cpp
        src/app/autoaway.h           src/app/autoaway.cpp
        src/app/conversationexport.h src/app/conversationexport.cpp
        src/app/spellbackend.h
        src/app/spellchecker.h       src/app/spellchecker.cpp
)

# adIRC's API for the scripts, run before each of them (ScriptManager)
qt_add_resources(adirc "scripting"
    PREFIX "/scripting"
    BASE src/app
    FILES src/app/scriptapi.js
)

# The translations of the interface (translations/adirc_<language>.ts),
# compiled into the resources as :/i18n/adirc_<language>.qm. Without Qt's
# Linguist tools, adIRC is only in English.
find_package(Qt6 QUIET OPTIONAL_COMPONENTS LinguistTools)
file(GLOB ADIRC_TS_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/translations/adirc_*.ts)
if(TARGET Qt6::lrelease)
    qt_add_lrelease(adirc TS_FILES ${ADIRC_TS_FILES} QM_FILES_OUTPUT_VARIABLE adirc_qm_files)
    qt_add_resources(adirc "translations"
        PREFIX "/i18n"
        BASE ${CMAKE_CURRENT_BINARY_DIR}
        FILES ${adirc_qm_files}
    )
else()
    message(WARNING "Qt's Linguist tools were not found (Qt6LinguistTools): adIRC will only be in English")
endif()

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
# The manual of the sources, for a build that is not installed (Manual)
target_compile_definitions(adirc PRIVATE ADIRC_VERSION="${PROJECT_VERSION}"
    ADIRC_MANUAL_SOURCE="${CMAKE_CURRENT_SOURCE_DIR}/docs/manual")
target_link_libraries(adirc PRIVATE
    adirc_core
    qt6keychain
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
)

# The notification sound (Notifier::playSound) and, on Windows, the icon and
# version information of adIRC.exe
# The time without input (IdleMonitor): GetLastInputInfo (user32, linked by
# default) on Windows, Core Graphics on macOS, the session's D-Bus services
# elsewhere
if(APPLE)
    target_link_libraries(adirc PRIVATE "-framework CoreGraphics")
elseif(NOT WIN32)
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_link_libraries(adirc PRIVATE Qt6::DBus)
    target_compile_definitions(adirc PRIVATE ADIRC_IDLE_DBUS)
endif()

# Spell checking (SpellBackend): Windows' own spell checker (ISpellChecker),
# that of macOS (NSSpellChecker), Hunspell's dictionaries elsewhere, when
# Hunspell is there (libhunspell-dev). The tests use the same.
if(WIN32)
    set(ADIRC_SPELL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/app/spellbackend_win.cpp)
    set(ADIRC_SPELL_LIBS ole32)
elseif(APPLE)
    set(ADIRC_SPELL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/app/spellbackend_mac.mm)
    set(ADIRC_SPELL_LIBS "-framework AppKit")
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(ADIRC_HUNSPELL QUIET IMPORTED_TARGET hunspell)
    endif()
    if(ADIRC_HUNSPELL_FOUND)
        set(ADIRC_SPELL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/app/spellbackend_hunspell.cpp)
        set(ADIRC_SPELL_LIBS PkgConfig::ADIRC_HUNSPELL)
    else()
        message(WARNING "Hunspell not found (libhunspell-dev): no spell checking")
        set(ADIRC_SPELL_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/app/spellbackend_none.cpp)
        set(ADIRC_SPELL_LIBS "")
    endif()
endif()
target_sources(adirc PRIVATE ${ADIRC_SPELL_SOURCES})
target_link_libraries(adirc PRIVATE ${ADIRC_SPELL_LIBS})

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

# The licenses, adIRC's and those of what the packages embed: QtKeychain's
# notice goes with its binaries
if(APPLE)
    set(ADIRC_LICENSE_DIR adIRC.app/Contents/Resources/licenses)
elseif(WIN32)
    set(ADIRC_LICENSE_DIR licenses)
else()
    set(ADIRC_LICENSE_DIR ${CMAKE_INSTALL_DATADIR}/licenses/adirc)
endif()
install(FILES LICENSE packaging/licenses/QtKeychain.txt DESTINATION ${ADIRC_LICENSE_DIR})

# The manual (docs/manual), which Help › Documentation opens (Manual)
if(APPLE)
    set(ADIRC_MANUAL_DIR adIRC.app/Contents/Resources/docs/manual)
elseif(WIN32)
    set(ADIRC_MANUAL_DIR docs/manual)
else()
    set(ADIRC_MANUAL_DIR ${CMAKE_INSTALL_DATADIR}/doc/adirc/manual)
endif()
install(DIRECTORY docs/manual/ DESTINATION ${ADIRC_MANUAL_DIR})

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
