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

add_test(
	NAME TestLiveTranslate
	COMMAND $<TARGET_FILE:TestLiveTranslate>
	# Specifying the working directory is necessary, to make sure the dependent DLLs are found (on Windows)
	WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
)
