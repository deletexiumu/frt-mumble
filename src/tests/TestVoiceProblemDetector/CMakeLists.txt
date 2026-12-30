# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

add_executable(TestVoiceProblemDetector
	TestVoiceProblemDetector.cpp
	"${CMAKE_SOURCE_DIR}/src/mumble/VoiceProblemDetector.cpp"
)

set_target_properties(TestVoiceProblemDetector PROPERTIES AUTOMOC ON)

target_include_directories(TestVoiceProblemDetector PRIVATE "${CMAKE_SOURCE_DIR}/src/mumble" "${CMAKE_SOURCE_DIR}/src/tests")
target_link_libraries(TestVoiceProblemDetector PRIVATE Qt6::Test)

add_test(
	NAME TestVoiceProblemDetector
	COMMAND $<TARGET_FILE:TestVoiceProblemDetector>
	# Specifying the working directory is necessary, to make sure the dependent DLLs are found (on Windows)
	WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
)
