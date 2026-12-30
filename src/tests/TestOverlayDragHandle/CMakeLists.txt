# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

add_executable(TestOverlayDragHandle TestOverlayDragHandle.cpp)

set_target_properties(TestOverlayDragHandle PROPERTIES AUTOMOC ON)

target_link_libraries(TestOverlayDragHandle PRIVATE mumble_client_lib)
if(TARGET deepfilternet_cargo)
	add_dependencies(TestOverlayDragHandle deepfilternet_cargo)
endif()
target_link_libraries(TestOverlayDragHandle PRIVATE Qt6::Test)

add_test(
	NAME TestOverlayDragHandle
	COMMAND $<TARGET_FILE:TestOverlayDragHandle>
	# Specifying the working directory is necessary, to make sure the dependent DLLs are found (on Windows)
	WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
)
