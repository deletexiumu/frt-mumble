# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.


cmake_minimum_required(VERSION 3.28...4.2)

set(BUILD_NUMBER CACHE STRING "The patch component of the version, taken from the release tag. Major and minor are set in project() below (docs/dev/updates.md).")
set(BUILD_RELEASE_DATE CACHE STRING "The release date to be used in the generated appstream metadata.")

if ("${BUILD_NUMBER}" STREQUAL "")
	if(packaging)
		message(FATAL_ERROR "Tried to create a Mumble package, without specifying BUILD_NUMBER!")
	else()
		set(BUILD_NUMBER "0")
	endif()
endif()

project(mumble
	VERSION "1.4.${BUILD_NUMBER}"
	DESCRIPTION "Open source, low-latency, high quality voice chat."
	HOMEPAGE_URL "https://github.com/deletexiumu/frt-mumble"
	LANGUAGES "C" "CXX"
)

# The Mumble release whose protocol and plugin API the client implements. Servers and plugins decide by this
# version what they can use, so it must not be derived from the client's own version.
set(MUMBLE_COMPATIBLE_VERSION_MAJOR 1)
set(MUMBLE_COMPATIBLE_VERSION_MINOR 7)
set(MUMBLE_COMPATIBLE_VERSION_PATCH 0)

set(3RDPARTY_DIR "${CMAKE_SOURCE_DIR}/3rdparty")
set(PLUGINS_DIR "${CMAKE_SOURCE_DIR}/plugins")

list(APPEND CMAKE_MODULE_PATH
	"${CMAKE_SOURCE_DIR}/cmake"
	"${CMAKE_SOURCE_DIR}/cmake/FindModules"
	"${3RDPARTY_DIR}/cmake-compiler-flags"
)

if(NOT DEFINED CMAKE_CXX_STANDARD OR CMAKE_CXX_STANDARD LESS 20)
	set(CMAKE_CXX_STANDARD 20)
endif()
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_OSX_DEPLOYMENT_TARGET 15)


include(project-utils)
include(TargetArch)
include(CheckIPOSupported)
include(dependencies)

find_package("Python" 3 COMPONENTS Interpreter REQUIRED)


check_ipo_supported(RESULT LTO_DEFAULT)



option(optimize "Build a heavily optimized version, specific to the machine it's being compiled on." OFF)
option(static "Build static binaries." OFF)
option(symbols "Build binaries in a way that allows easier debugging." OFF)
option(warnings-as-errors "All warnings are treated as errors." ON)
option(use-timestamps "Allow using compile-time timestamps" ON)

option(client "Build the client (Mumble)" ON)
option(packaging "Build package." OFF)
option(tests "Build tests." ${packaging})
option(plugins "Build plugins." ON)

if (WIN32)
	option(skip-msi-rebuild "Prevent rebuilding installer MSI files from source. Used to be able to include signed MSI files in the bundle." OFF)
endif()

option(debug-dependency-search "Prints extended information during the search for the needed dependencies" OFF)

if(NOT CMAKE_BUILD_TYPE)
	set_property(CACHE CMAKE_BUILD_TYPE PROPERTY VALUE "Release")
elseif(CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_definitions(
        "-DDEBUG"
        "-DSNAPSHOT_BUILD"
    )
endif()

if (NOT DEFINED CMAKE_CXX_SCAN_FOR_MODULES)
	# For now, we don't use C++ modules, so we can save ourselves the overhead
	# of scanning every source file (and excluding them from unity buils)
	set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif()

option(lto "Enables link-time optimizations for release builds" ${LTO_DEFAULT})

include(compiler)
include(os)

target_architecture(MUMBLE_TARGET_ARCH)
string(TOLOWER "${MUMBLE_TARGET_ARCH}" MUMBLE_TARGET_ARCH)

# On macOS universal builds, CMAKE_OSX_ARCHITECTURES (and thus target_architecture())
# can result in a CMake list (e.g. "arm64;x86_64"). Using that list directly in
# compile definitions breaks quoting for some generators (notably Unix Makefiles).
# For those cases, expose a stable, single-string arch identifier.
if(APPLE AND MUMBLE_TARGET_ARCH MATCHES ";")
	set(MUMBLE_TARGET_ARCH "universal")
endif()

option(overlay "Build overlay." ${client})
if(64_BIT AND NOT APPLE AND NOT MUMBLE_TARGET_ARCH STREQUAL "arm64")
	option(overlay-xcompile "Build 32 bit overlay library, necessary for the overlay to work with 32 bit processes." ${client})
endif()

message(STATUS "##################################################")
message(STATUS "Mumble version:              ${PROJECT_VERSION}")
message(STATUS "Architecture:                ${MUMBLE_TARGET_ARCH}")
if(NOT IS_MULTI_CONFIG)
    message(STATUS "Build type:                  ${CMAKE_BUILD_TYPE}")
else()
    message(STATUS "Using multi-config generator that will determine build type on-the-fly")
endif()
message(STATUS "Using LTO in release builds: ${lto}")
message(STATUS "##################################################")

include(install-paths)

# We have to check for BUILD_TESTING before including CTest as CTest defines this variable
if(DEFINED BUILD_TESTING AND NOT BUILD_TESTING_CHECKED)
	message(WARNING "Use of option \"BUILD_TESTING\" is deprecated. Use \"tests\" instead.")

	if(NOT tests)
		# Allow deprecated option to enable tests if they had been disabled otherwise
		set(tests "${BUILD_TESTING}")
	endif()
endif()

set(BUILD_TESTING_CHECKED ON INTERNAL CACHE BOOL "Persistent helper variable" FORCE)

if(tests)
	include(CTest)
endif()

if (WIN32)
	set(MUMBLE_TARGET_OS "windows")
elseif (APPLE)
	set(MUMBLE_TARGET_OS "macos")
else()
	message(FATAL_ERROR "Unable to determine target OS")
endif()

# Get compilation year
if (use-timestamps)
	string(TIMESTAMP MUMBLE_BUILD_YEAR "%Y")
else()
	set(MUMBLE_BUILD_YEAR "now")
endif()

# Make the build year accessible as a macro
add_compile_definitions(MUMBLE_BUILD_YEAR=${MUMBLE_BUILD_YEAR})

# Make sure that math constants are always defined
add_compile_definitions(_USE_MATH_DEFINES)


# Provide the information about the target architecture to all Mumble source files in form of a macro
add_compile_definitions(MUMBLE_TARGET_ARCH="${MUMBLE_TARGET_ARCH}")

# Also provide information about the target OS
add_compile_definitions(MUMBLE_TARGET_OS="${MUMBLE_TARGET_OS}")


set(CMAKE_UNITY_BUILD_BATCH_SIZE 40)
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ${lto})
set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_DEBUG OFF)

if(g15 AND WIN32)
	add_subdirectory("helpers/g15helper")
endif()

if(client OR overlay)
	add_subdirectory(ipcutils)
endif()

if(overlay AND WIN32)
	add_subdirectory(overlay)
endif()

if(plugins AND client)
	add_subdirectory(plugins)
endif()

if (packaging AND WIN32)
	set(VC_REDIST_PATH "${PROJECT_BINARY_DIR}/installer/VC_redist.x64.exe")
	# The installer of Visual Studio 2026. The one of 2022 (vs/17) stays at 14.44, older than the compilers of 2026.
	set(VC_REDIST_URL "https://aka.ms/vs/18/release/vc_redist.x64.exe")
	file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/installer")
	set(VC_REDIST_CACHE_DIR "" CACHE PATH
		"Keeps the downloaded VC_redist.x64.exe, which builds then use for a week instead of a download")
	# Microsoft updates the installer along with the compiler, and the installer must not be older than the compiler.
	# Therefore each address and compiler version gets its own copy, and a copy is replaced after a week.
	set(VC_REDIST_CACHE_MAX_AGE 604800)

	set(VC_REDIST_CACHE "")
	set(VC_REDIST_CACHE_IS_FRESH FALSE)
	if(VC_REDIST_CACHE_DIR)
		string(SHA1 VC_REDIST_URL_HASH "${VC_REDIST_URL}")
		string(SUBSTRING "${VC_REDIST_URL_HASH}" 0 8 VC_REDIST_URL_HASH)
		set(VC_REDIST_CACHE
			"${VC_REDIST_CACHE_DIR}/${VC_REDIST_URL_HASH}/${CMAKE_CXX_COMPILER_VERSION}/VC_redist.x64.exe")
		if(EXISTS "${VC_REDIST_CACHE}")
			file(TIMESTAMP "${VC_REDIST_CACHE}" VC_REDIST_CACHE_TIME "%s" UTC)
			string(TIMESTAMP VC_REDIST_NOW "%s" UTC)
			math(EXPR VC_REDIST_CACHE_AGE "${VC_REDIST_NOW} - ${VC_REDIST_CACHE_TIME}")
			if(VC_REDIST_CACHE_AGE LESS VC_REDIST_CACHE_MAX_AGE)
				set(VC_REDIST_CACHE_IS_FRESH TRUE)
			endif()
		endif()
	endif()

	if(VC_REDIST_CACHE_IS_FRESH)
		message(STATUS "Using the kept VC redist installer ${VC_REDIST_CACHE}")
		file(COPY_FILE "${VC_REDIST_CACHE}" "${VC_REDIST_PATH}")
	else()
		# With an older copy to fall back to, one attempt is enough
		if(VC_REDIST_CACHE AND EXISTS "${VC_REDIST_CACHE}")
			set(VC_REDIST_ATTEMPTS 1)
		else()
			set(VC_REDIST_ATTEMPTS 3)
		endif()

		foreach(ATTEMPT RANGE 1 ${VC_REDIST_ATTEMPTS})
			file(
				DOWNLOAD "${VC_REDIST_URL}" "${VC_REDIST_PATH}.part"
				STATUS VC_REDIST_DOWNLOAD_STATUS
				INACTIVITY_TIMEOUT 30
				TIMEOUT 300
			)
			list(GET VC_REDIST_DOWNLOAD_STATUS 0 STATUS_CODE)
			list(GET VC_REDIST_DOWNLOAD_STATUS 1 ERROR_MSG)
			if(STATUS_CODE EQUAL "0")
				break()
			endif()
			file(REMOVE "${VC_REDIST_PATH}.part")
			message(WARNING "Attempt ${ATTEMPT} at downloading the VC redist installer failed: ${ERROR_MSG}")
		endforeach()

		if(STATUS_CODE EQUAL "0")
			file(RENAME "${VC_REDIST_PATH}.part" "${VC_REDIST_PATH}")
			if(VC_REDIST_CACHE)
				# Only a complete copy may get the name that builds look for
				get_filename_component(VC_REDIST_CACHE_PARENT "${VC_REDIST_CACHE}" DIRECTORY)
				file(MAKE_DIRECTORY "${VC_REDIST_CACHE_PARENT}")
				file(COPY_FILE "${VC_REDIST_PATH}" "${VC_REDIST_CACHE}.part")
				file(TOUCH "${VC_REDIST_CACHE}.part")
				file(RENAME "${VC_REDIST_CACHE}.part" "${VC_REDIST_CACHE}")
			endif()
		elseif(VC_REDIST_CACHE AND EXISTS "${VC_REDIST_CACHE}")
			message(WARNING "Using the kept VC redist installer ${VC_REDIST_CACHE}, which is older than a week")
			file(COPY_FILE "${VC_REDIST_CACHE}" "${VC_REDIST_PATH}")
		else()
			message(FATAL_ERROR "Failed at downloading the VC redist installer: ${ERROR_MSG}")
		endif()
	endif()

	execute_process(COMMAND
		powershell -Command "
			$exe = (Get-Item -path '${VC_REDIST_PATH}')
			$exe.VersionInfo.ProductVersion"
		OUTPUT_VARIABLE VC_REDIST_VERSION
		RESULT_VARIABLE VC_REDIST_VERSION_STATUS
	)

	if (NOT (VC_REDIST_VERSION_STATUS EQUAL "0"))
		message(FATAL_ERROR "Failed at extracting the VC redist version")
	endif()

	string(STRIP "${VC_REDIST_VERSION}" VC_REDIST_VERSION)

	# Programs from a compiler 19.X need at least the runtime 14.X
	if(VC_REDIST_VERSION MATCHES "^14\\.([0-9]+)")
		set(VC_REDIST_MINOR "${CMAKE_MATCH_1}")
		if(CMAKE_CXX_COMPILER_VERSION MATCHES "^19\\.([0-9]+)" AND VC_REDIST_MINOR LESS CMAKE_MATCH_1)
			message(FATAL_ERROR
				"The VC redist installer ${VC_REDIST_VERSION} is older than the compiler ${CMAKE_CXX_COMPILER_VERSION}")
		endif()
	endif()

	message(STATUS "Using VC redist >= ${VC_REDIST_VERSION} as dependency")
endif()

if(client)
	add_subdirectory(src)
endif()

if(packaging)
	file(COPY
		${CMAKE_SOURCE_DIR}/installer/gpl.txt
		${CMAKE_SOURCE_DIR}/installer/lgpl.txt
		${CMAKE_SOURCE_DIR}/installer/Mumble.rtf
		${CMAKE_SOURCE_DIR}/installer/portaudio.txt
		${CMAKE_SOURCE_DIR}/installer/qt.txt
		${CMAKE_SOURCE_DIR}/installer/speex.txt
		DESTINATION
			${CMAKE_BINARY_DIR}/licenses
	)
	if(WIN32)
		file(COPY
			${CMAKE_SOURCE_DIR}/installer/bannrbmp.bmp
			${CMAKE_SOURCE_DIR}/installer/dlgbmp.bmp
			${CMAKE_SOURCE_DIR}/installer/Theme.xml
			DESTINATION
				${CMAKE_BINARY_DIR}/installer
		)

		file(COPY
			${CMAKE_SOURCE_DIR}/icons/mumble.ico
			DESTINATION
				${CMAKE_BINARY_DIR}/installer/icons
		)
	endif()
endif()
