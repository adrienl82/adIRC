# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_executable(tst_irccore tst_irccore.cpp)
target_link_libraries(tst_irccore PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_irccore COMMAND tst_irccore)

qt_add_executable(tst_logstore tst_logstore.cpp)
target_link_libraries(tst_logstore PRIVATE adirc_core Qt6::Sql Qt6::Test)
add_test(NAME tst_logstore COMMAND tst_logstore)

qt_add_executable(tst_ircconnection tst_ircconnection.cpp fakeserver.h)
target_link_libraries(tst_ircconnection PRIVATE adirc_core Qt6::Network Qt6::Test)
# Self-signed certificates and keys made for the tests (data/tls/README.md)
qt_add_resources(tst_ircconnection "tls" PREFIX "/tls" BASE data/tls FILES
    data/tls/server-a.pem data/tls/server-b.pem
    data/tls/client.pem data/tls/client-pkcs1.pem data/tls/client-ec.pem data/tls/client-ec-sec1.pem
    data/tls/client-locked.pem data/tls/client-nokey.pem)
add_test(NAME tst_ircconnection COMMAND tst_ircconnection)

qt_add_executable(tst_hexchatlog tst_hexchatlog.cpp)
target_link_libraries(tst_hexchatlog PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_hexchatlog COMMAND tst_hexchatlog)

qt_add_executable(tst_hexchatconfig tst_hexchatconfig.cpp)
target_link_libraries(tst_hexchatconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_hexchatconfig COMMAND tst_hexchatconfig)

qt_add_executable(tst_mircconfig tst_mircconfig.cpp)
target_link_libraries(tst_mircconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_mircconfig COMMAND tst_mircconfig)

qt_add_executable(tst_kvircconfig tst_kvircconfig.cpp)
target_link_libraries(tst_kvircconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_kvircconfig COMMAND tst_kvircconfig)

qt_add_executable(tst_irssiconfig tst_irssiconfig.cpp)
target_link_libraries(tst_irssiconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_irssiconfig COMMAND tst_irssiconfig)

qt_add_executable(tst_weechatconfig tst_weechatconfig.cpp)
target_link_libraries(tst_weechatconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_weechatconfig COMMAND tst_weechatconfig)

qt_add_executable(tst_konversationconfig tst_konversationconfig.cpp)
target_link_libraries(tst_konversationconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_konversationconfig COMMAND tst_konversationconfig)

qt_add_executable(tst_xchatconfig tst_xchatconfig.cpp)
target_link_libraries(tst_xchatconfig PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_xchatconfig COMMAND tst_xchatconfig)

qt_add_executable(tst_ignorelist tst_ignorelist.cpp)
target_link_libraries(tst_ignorelist PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_ignorelist COMMAND tst_ignorelist)

# IRCv3 typing notifications: what is told when, who writes
qt_add_executable(tst_typing tst_typing.cpp)
target_link_libraries(tst_typing PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_typing COMMAND tst_typing)

# Away from the computer: when, what was missed meanwhile, the settings
qt_add_executable(tst_away tst_away.cpp
    ${CMAKE_SOURCE_DIR}/src/app/autoaway.h ${CMAKE_SOURCE_DIR}/src/app/autoaway.cpp
    ${CMAKE_SOURCE_DIR}/src/app/idlemonitor.h ${CMAKE_SOURCE_DIR}/src/app/idlemonitor.cpp)
target_include_directories(tst_away PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_away PRIVATE adirc_core Qt6::Qml Qt6::Test)
if(APPLE)
    target_link_libraries(tst_away PRIVATE "-framework CoreGraphics")
elseif(NOT WIN32)
    find_package(Qt6 REQUIRED COMPONENTS DBus Gui)
    target_link_libraries(tst_away PRIVATE Qt6::DBus Qt6::Gui)
    target_compile_definitions(tst_away PRIVATE ADIRC_IDLE_DBUS)
endif()
add_test(NAME tst_away COMMAND tst_away)

qt_add_executable(tst_highlighter tst_highlighter.cpp)
target_link_libraries(tst_highlighter PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_highlighter COMMAND tst_highlighter)

qt_add_executable(tst_formatting tst_formatting.cpp)
target_link_libraries(tst_formatting PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_formatting COMMAND tst_formatting)

# The scrollback model of the application and its filter, alone
qt_add_executable(tst_messagemodel tst_messagemodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/messagemodel.h ${CMAKE_SOURCE_DIR}/src/app/messagemodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/messagefilter.h ${CMAKE_SOURCE_DIR}/src/app/messagefilter.cpp)
target_include_directories(tst_messagemodel PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_messagemodel PRIVATE adirc_core Qt6::Qml Qt6::Test)
add_test(NAME tst_messagemodel COMMAND tst_messagemodel)

# The channel list (LIST) and its search
qt_add_executable(tst_channellist tst_channellist.cpp
    ${CMAKE_SOURCE_DIR}/src/app/channellistmodel.h ${CMAKE_SOURCE_DIR}/src/app/channellistmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/channellistfilter.h ${CMAKE_SOURCE_DIR}/src/app/channellistfilter.cpp)
target_include_directories(tst_channellist PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_channellist PRIVATE adirc_core Qt6::Qml Qt6::Test)
add_test(NAME tst_channellist COMMAND tst_channellist)

# The members of a channel, and the orders of their list
qt_add_executable(tst_memberlist tst_memberlist.cpp
    ${CMAKE_SOURCE_DIR}/src/app/userlistmodel.h ${CMAKE_SOURCE_DIR}/src/app/userlistmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/membersortmodel.h ${CMAKE_SOURCE_DIR}/src/app/membersortmodel.cpp)
target_include_directories(tst_memberlist PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_memberlist PRIVATE adirc_core Qt6::Qml Qt6::Test)
add_test(NAME tst_memberlist COMMAND tst_memberlist)

# DCC: the protocol, file names, and transfers and chats between two ends
qt_add_executable(tst_dcc tst_dcc.cpp
    ${CMAKE_SOURCE_DIR}/src/app/dcctransfer.h ${CMAKE_SOURCE_DIR}/src/app/dcctransfer.cpp)
target_include_directories(tst_dcc PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_dcc PRIVATE adirc_core Qt6::Network Qt6::Qml Qt6::Test)
add_test(NAME tst_dcc COMMAND tst_dcc)

# The translations: complete, with the texts' placeholders, built into the
# resources, and up to date with the sources (lupdate)
if(TARGET Qt6::lrelease AND TARGET Qt6::lupdate)
    qt_add_executable(tst_translations tst_translations.cpp
        ${CMAKE_SOURCE_DIR}/src/app/language.h ${CMAKE_SOURCE_DIR}/src/app/language.cpp)
    target_include_directories(tst_translations PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
    target_link_libraries(tst_translations PRIVATE Qt6::Core Qt6::Test)
    qt_add_lrelease(tst_translations TS_FILES ${ADIRC_TS_FILES} QM_FILES_OUTPUT_VARIABLE tst_qm_files)
    qt_add_resources(tst_translations "translations" PREFIX "/i18n" BASE ${CMAKE_CURRENT_BINARY_DIR} FILES ${tst_qm_files})
    target_compile_definitions(tst_translations PRIVATE
        ADIRC_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
        ADIRC_LUPDATE="$<TARGET_FILE:Qt6::lupdate>")
    add_test(NAME tst_translations COMMAND tst_translations)
endif()

# The manual: where adIRC finds it once installed, and its pages, links
# and pictures (docs/manual)
qt_add_executable(tst_manual tst_manual.cpp
    ${CMAKE_SOURCE_DIR}/src/app/manual.h ${CMAKE_SOURCE_DIR}/src/app/manual.cpp)
target_include_directories(tst_manual PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_manual PRIVATE Qt6::Core Qt6::Test)
target_compile_definitions(tst_manual PRIVATE ADIRC_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME tst_manual COMMAND tst_manual)

# The number on adIRC's icon: what counts, and the icon of the notification
# area with it
qt_add_executable(tst_badge tst_badge.cpp
    ${CMAKE_SOURCE_DIR}/src/app/mentionbadge.h ${CMAKE_SOURCE_DIR}/src/app/mentionbadge.cpp)
target_include_directories(tst_badge PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_badge PRIVATE adirc_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
qt_add_resources(tst_badge "icons" PREFIX "/icons" BASE ${CMAKE_SOURCE_DIR}/packaging/icons FILES
    ${CMAKE_SOURCE_DIR}/packaging/icons/adirc-16.png ${CMAKE_SOURCE_DIR}/packaging/icons/adirc-32.png
    ${CMAKE_SOURCE_DIR}/packaging/icons/adirc-64.png)
add_test(NAME tst_badge COMMAND tst_badge)
# Without a display there (CI); Windows and macOS draw with their own
# platform, which has the system's fonts for the number
if(NOT WIN32 AND NOT APPLE)
    set_tests_properties(tst_badge PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

# One adIRC per profile
qt_add_executable(tst_singleinstance tst_singleinstance.cpp
    ${CMAKE_SOURCE_DIR}/src/app/singleinstance.h ${CMAKE_SOURCE_DIR}/src/app/singleinstance.cpp)
target_include_directories(tst_singleinstance PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_singleinstance PRIVATE Qt6::Network Qt6::Test)
add_test(NAME tst_singleinstance COMMAND tst_singleinstance)

# adIRC as the program of irc:// links
qt_add_executable(tst_linkhandler tst_linkhandler.cpp
    ${CMAKE_SOURCE_DIR}/src/app/linkhandler.h ${CMAKE_SOURCE_DIR}/src/app/linkhandler.cpp)
target_include_directories(tst_linkhandler PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_linkhandler PRIVATE Qt6::Core Qt6::Test)
add_test(NAME tst_linkhandler COMMAND tst_linkhandler)

# The passwords of the servers: where they go, and when they move
qt_add_executable(tst_secrets tst_secrets.cpp
    ${CMAKE_SOURCE_DIR}/src/app/secretstore.h ${CMAKE_SOURCE_DIR}/src/app/secretstore.cpp
    ${CMAKE_SOURCE_DIR}/src/app/serversecrets.h ${CMAKE_SOURCE_DIR}/src/app/serversecrets.cpp)
target_include_directories(tst_secrets PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_secrets PRIVATE qt6keychain Qt6::Test)
add_test(NAME tst_secrets COMMAND tst_secrets)

# When to alert the user
qt_add_executable(tst_notifier tst_notifier.cpp
    ${CMAKE_SOURCE_DIR}/src/app/notifier.h ${CMAKE_SOURCE_DIR}/src/app/notifier.cpp)
target_include_directories(tst_notifier PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_notifier PRIVATE adirc_core Qt6::Qml Qt6::Test)
if(WIN32)
    target_link_libraries(tst_notifier PRIVATE winmm)
elseif(APPLE)
    target_link_libraries(tst_notifier PRIVATE "-framework AudioToolbox")
endif()
add_test(NAME tst_notifier COMMAND tst_notifier)

# What screen readers are told as it comes
qt_add_executable(tst_announcer tst_announcer.cpp
    ${CMAKE_SOURCE_DIR}/src/app/announcer.h ${CMAKE_SOURCE_DIR}/src/app/announcer.cpp
    ${CMAKE_SOURCE_DIR}/src/app/messagemodel.h ${CMAKE_SOURCE_DIR}/src/app/messagemodel.cpp)
target_include_directories(tst_announcer PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_announcer PRIVATE adirc_core Qt6::Gui Qt6::Qml Qt6::Test)
add_test(NAME tst_announcer COMMAND tst_announcer)

# The previews of links: what is read of a page, the pictures, and the
# requests to a local web server
qt_add_executable(tst_linkpreview tst_linkpreview.cpp
    ${CMAKE_SOURCE_DIR}/src/app/linkpreviewer.h ${CMAKE_SOURCE_DIR}/src/app/linkpreviewer.cpp)
target_include_directories(tst_linkpreview PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_linkpreview PRIVATE adirc_core Qt6::Network Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
add_test(NAME tst_linkpreview COMMAND tst_linkpreview)

# A session against a scripted server: the settings of a channel (its
# topic, modes and lists) and what is shown of the answers
set(ADIRC_SESSION_SOURCES ircsession buffer messagemodel userlistmodel channellistmodel messagelog
    certificateinfo masklistmodel)
list(TRANSFORM ADIRC_SESSION_SOURCES PREPEND ${CMAKE_SOURCE_DIR}/src/app/ OUTPUT_VARIABLE session_files)
set(session_sources)
foreach(file IN LISTS session_files)
    list(APPEND session_sources ${file}.h ${file}.cpp)
endforeach()
qt_add_executable(tst_ircsession tst_ircsession.cpp fakeserver.h ${session_sources})
target_include_directories(tst_ircsession PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_ircsession PRIVATE adirc_core Qt6::Network Qt6::Qml Qt6::Test)
qt_add_resources(tst_ircsession "sessiontls" PREFIX "/tls" BASE data/tls FILES
    data/tls/server-a.pem data/tls/server-b.pem)
add_test(NAME tst_ircsession COMMAND tst_ircsession)

# The messages meant for the user (MentionList) as a session gets them,
# read again from the logs, and shown where they were said
qt_add_executable(tst_mentions tst_mentions.cpp fakeserver.h ${session_sources}
    ${CMAKE_SOURCE_DIR}/src/app/logsearch.h ${CMAKE_SOURCE_DIR}/src/app/logsearch.cpp
    ${CMAKE_SOURCE_DIR}/src/app/language.h ${CMAKE_SOURCE_DIR}/src/app/language.cpp
    ${CMAKE_SOURCE_DIR}/src/app/loglinelist.h ${CMAKE_SOURCE_DIR}/src/app/loglinelist.cpp
    ${CMAKE_SOURCE_DIR}/src/app/mentionlist.h ${CMAKE_SOURCE_DIR}/src/app/mentionlist.cpp
    ${CMAKE_SOURCE_DIR}/src/app/linklist.h ${CMAKE_SOURCE_DIR}/src/app/linklist.cpp)
target_include_directories(tst_mentions PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_mentions PRIVATE adirc_core Qt6::Network Qt6::Qml Qt6::Test)
add_test(NAME tst_mentions COMMAND tst_mentions)

# The conversations written to files: the text and the page made of their
# lines, and the choices of the dialog over a log
qt_add_executable(tst_export tst_export.cpp
    ${CMAKE_SOURCE_DIR}/src/app/conversationexport.h ${CMAKE_SOURCE_DIR}/src/app/conversationexport.cpp
    ${CMAKE_SOURCE_DIR}/src/app/messagelog.h ${CMAKE_SOURCE_DIR}/src/app/messagelog.cpp
    ${CMAKE_SOURCE_DIR}/src/app/desktop.h ${CMAKE_SOURCE_DIR}/src/app/desktop.cpp
    ${CMAKE_SOURCE_DIR}/src/app/language.h ${CMAKE_SOURCE_DIR}/src/app/language.cpp)
target_include_directories(tst_export PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_export PRIVATE adirc_core Qt6::Gui Qt6::Qml Qt6::Test)
add_test(NAME tst_export COMMAND tst_export)

# Spell checking: the words of a message, the checker over dictionaries made
# for the test, and the system's spell checker where it has English
qt_add_executable(tst_spelling tst_spelling.cpp
    ${CMAKE_SOURCE_DIR}/src/app/spellchecker.h ${CMAKE_SOURCE_DIR}/src/app/spellchecker.cpp
    ${CMAKE_SOURCE_DIR}/src/app/spellbackend.h ${ADIRC_SPELL_SOURCES}
    ${CMAKE_SOURCE_DIR}/src/app/language.h ${CMAKE_SOURCE_DIR}/src/app/language.cpp)
target_include_directories(tst_spelling PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_spelling PRIVATE adirc_core Qt6::Qml Qt6::Test ${ADIRC_SPELL_LIBS})
add_test(NAME tst_spelling COMMAND tst_spelling)

# The scripts (QJSEngine) of a session against a scripted server: their API,
# the events they hear, their commands, timers and what they keep, those
# that run too long
qt_add_executable(tst_scripts tst_scripts.cpp fakeserver.h ${session_sources}
    ${CMAKE_SOURCE_DIR}/src/app/scriptmanager.h ${CMAKE_SOURCE_DIR}/src/app/scriptmanager.cpp)
target_include_directories(tst_scripts PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
target_link_libraries(tst_scripts PRIVATE adirc_core Qt6::Network Qt6::Gui Qt6::Qml Qt6::Test)
qt_add_resources(tst_scripts "scripting" PREFIX "/scripting" BASE ${CMAKE_SOURCE_DIR}/src/app
    FILES ${CMAKE_SOURCE_DIR}/src/app/scriptapi.js)
add_test(NAME tst_scripts COMMAND tst_scripts)
