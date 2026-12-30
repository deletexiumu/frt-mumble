# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

add_executable(TestLiveTranslate
	TestLiveTranslate.cpp
	"${CMAKE_SOURCE_DIR}/src/mumble/livetranslate/livetranslate.qrc"
)

set_target_properties(TestLiveTranslate PROPERTIES AUTOMOC ON AUTORCC ON)

target_link_libraries(TestLiveTranslate PRIVATE mumble_client_lib Qt6::Test)

# Many test functions wait for the service's real timeouts, which adds up to about two minutes. Each function is
# its own test, so that "ctest -j" runs them side by side. They don't share state: every one starts its own servers
# on free ports and uses its own temporary directory.
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/TestLiveTranslate.cpp" TEST_FUNCTION_LINES REGEX "^\tvoid [A-Za-z0-9_]+\\(\\) {")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/TestLiveTranslate.cpp")
list(LENGTH TEST_FUNCTION_LINES TEST_FUNCTION_COUNT)
if(TEST_FUNCTION_COUNT LESS 10)
	message(FATAL_ERROR "Found only ${TEST_FUNCTION_COUNT} test functions in TestLiveTranslate.cpp: does the regex above still match them?")
endif()

foreach(LINE IN LISTS TEST_FUNCTION_LINES)
	string(REGEX REPLACE "^\tvoid ([A-Za-z0-9_]+).*$" "\\1" TEST_FUNCTION "${LINE}")
	add_test(
		NAME "TestLiveTranslate.${TEST_FUNCTION}"
		COMMAND $<TARGET_FILE:TestLiveTranslate> "${TEST_FUNCTION}"
		# Specifying the working directory is necessary, to make sure the dependent DLLs are found (on Windows)
		WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
	)
endforeach()
