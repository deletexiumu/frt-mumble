# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

set(MUMBLE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/src/mumble")

add_executable(TestUpdatePackage
	TestUpdatePackage.cpp

	"${MUMBLE_SOURCE_DIR}/updates/UpdatePackage.cpp"
	"${MUMBLE_SOURCE_DIR}/updates/UpdatePackage.h"
)

set_target_properties(TestUpdatePackage PROPERTIES AUTOMOC ON)

target_include_directories(TestUpdatePackage PRIVATE "${MUMBLE_SOURCE_DIR}/updates")
target_compile_definitions(TestUpdatePackage PRIVATE "FIXTURE_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}\"")

target_link_libraries(TestUpdatePackage PRIVATE shared Qt6::Test)

add_test(NAME TestUpdatePackage COMMAND $<TARGET_FILE:TestUpdatePackage>)
