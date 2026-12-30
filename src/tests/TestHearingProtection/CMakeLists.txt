# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

add_executable(TestHearingProtection
	TestHearingProtection.cpp
	"${CMAKE_SOURCE_DIR}/src/mumble/HearingProtection.cpp"
)

set_target_properties(TestHearingProtection PROPERTIES AUTOMOC ON)

target_include_directories(TestHearingProtection PRIVATE "${CMAKE_SOURCE_DIR}/src/mumble" "${CMAKE_SOURCE_DIR}/src/tests")
target_link_libraries(TestHearingProtection PRIVATE Qt6::Test)

add_test(
	NAME TestHearingProtection
	COMMAND $<TARGET_FILE:TestHearingProtection>
	# Specifying the working directory is necessary, to make sure the dependent DLLs are found (on Windows)
	WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
)
