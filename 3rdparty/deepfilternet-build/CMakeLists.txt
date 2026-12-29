# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

# Builds the DeepFilterNet3 wrapper crate in this directory with cargo and provides it as the "deepfilternet"
# target. Expects CARGO_EXECUTABLE and DEEPFILTERNET_RUST_TARGET to be set.

# A target directory outside the build directory lets cargo reuse what it built before, e.g. on CI machines that
# start every build in a new build directory. A clean build of the crate and its dependencies takes minutes.
set(DEEPFILTERNET_CARGO_TARGET_DIR "${CMAKE_CURRENT_BINARY_DIR}/cargo" CACHE PATH "Cargo's target directory for DeepFilterNet3")

if(WIN32)
	set(DEEPFILTERNET_LIB_NAME "mumble_deepfilter.lib")
else()
	set(DEEPFILTERNET_LIB_NAME "libmumble_deepfilter.a")
endif()
set(DEEPFILTERNET_LIB "${DEEPFILTERNET_CARGO_TARGET_DIR}/${DEEPFILTERNET_RUST_TARGET}/release/${DEEPFILTERNET_LIB_NAME}")

# MACOSX_DEPLOYMENT_TARGET isn't passed on: with it, cargo 1.90 fails to find the proc-macro crates that it built for
# the host. Rust's default deployment target for macOS (11.0 on arm64, 10.12 on x86_64) is lower than Mumble's anyway.
set(DEEPFILTERNET_CARGO_ENV "CARGO_TARGET_DIR=${DEEPFILTERNET_CARGO_TARGET_DIR}")

add_custom_command(
	OUTPUT "${DEEPFILTERNET_LIB}"
	COMMAND "${CMAKE_COMMAND}" -E env ${DEEPFILTERNET_CARGO_ENV}
		"${CARGO_EXECUTABLE}" build --release --locked
		--manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml"
		--target "${DEEPFILTERNET_RUST_TARGET}"
	DEPENDS
		"${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml"
		"${CMAKE_CURRENT_SOURCE_DIR}/Cargo.lock"
		"${CMAKE_CURRENT_SOURCE_DIR}/src/lib.rs"
	COMMENT "Building DeepFilterNet3 with cargo"
	USES_TERMINAL
)
add_custom_target(deepfilternet_cargo DEPENDS "${DEEPFILTERNET_LIB}")

# Executables that link the library have to depend on deepfilternet_cargo themselves. A dependency of this target would
# make everything that links it, such as mumble_client_lib, wait for cargo before compiling anything.
add_library(deepfilternet INTERFACE)
target_include_directories(deepfilternet INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_link_libraries(deepfilternet INTERFACE "${DEEPFILTERNET_LIB}")

# The system libraries that Rust's standard library and the crate's dependencies need
# (as reported by "cargo rustc --release -- --print native-static-libs").
if(WIN32)
	target_link_libraries(deepfilternet INTERFACE advapi32 bcrypt kernel32 ntdll userenv ws2_32 dbghelp)
elseif(APPLE)
	target_link_libraries(deepfilternet INTERFACE iconv)
endif()
