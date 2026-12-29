# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

set(MUMBLE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/src/mumble")

add_executable(TestBranding
	TestBranding.cpp

	"${MUMBLE_SOURCE_DIR}/Branding.cpp"
	"${MUMBLE_SOURCE_DIR}/Branding.h"
)

set_target_properties(TestBranding PROPERTIES AUTOMOC ON)

target_include_directories(TestBranding PRIVATE "${MUMBLE_SOURCE_DIR}")

target_link_libraries(TestBranding PRIVATE shared Qt6::Test)

add_test(NAME TestBranding COMMAND $<TARGET_FILE:TestBranding>)
