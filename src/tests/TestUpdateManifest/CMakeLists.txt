# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

set(MUMBLE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/src/mumble")

add_executable(TestUpdateManifest
	TestUpdateManifest.cpp

	"${MUMBLE_SOURCE_DIR}/updates/UpdateManifest.cpp"
	"${MUMBLE_SOURCE_DIR}/updates/UpdateManifest.h"
)

set_target_properties(TestUpdateManifest PROPERTIES AUTOMOC ON)

target_include_directories(TestUpdateManifest PRIVATE "${MUMBLE_SOURCE_DIR}/updates")
target_compile_definitions(TestUpdateManifest PRIVATE "FIXTURE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

target_link_libraries(TestUpdateManifest PRIVATE shared Qt6::Test)

add_test(NAME TestUpdateManifest COMMAND $<TARGET_FILE:TestUpdateManifest>)
