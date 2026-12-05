# SPDX-License-Identifier: GPL-3.0-or-later
find_package(Qt6 REQUIRED COMPONENTS Test)

qt_add_executable(tst_irccore tst_irccore.cpp)
target_link_libraries(tst_irccore PRIVATE adirc_core Qt6::Test)
add_test(NAME tst_irccore COMMAND tst_irccore)

qt_add_executable(tst_logstore tst_logstore.cpp)
target_link_libraries(tst_logstore PRIVATE adirc_core Qt6::Sql Qt6::Test)
add_test(NAME tst_logstore COMMAND tst_logstore)
