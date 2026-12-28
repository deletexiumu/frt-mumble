# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

include(FetchContent)

set(RNNOISE_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../rnnoise-src")
set(RNNOISE_MODEL_URL "https://media.xiph.org/rnnoise/models/rnnoise_data-")

if(NOT EXISTS "${RNNOISE_SRC_DIR}/COPYING")
	message(FATAL_ERROR
		"${RNNOISE_SRC_DIR} was not found.\n"
		"Please checkout the submodule:\n"
		"git submodule update --init --recursive"
	)
endif()

if(WIN32)
	add_library(rnnoise SHARED)
	set_target_properties(rnnoise PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
	if(MINGW)
		# Remove "lib" prefix.
		set_target_properties(rnnoise PROPERTIES PREFIX "")
	endif()
	target_compile_definitions(rnnoise
		PRIVATE
			"WIN32"
			"DLL_EXPORT"
	)
else()
	add_library(rnnoise STATIC)
endif()

target_compile_definitions(rnnoise
	PRIVATE
		"HAVE_CONFIG_H"
		# Use the quantized weights, as upstream does by default. The model also carries float copies of them,
		# which are only meant for debugging and are both much slower and much larger.
		"DISABLE_DEBUG_FLOAT"
)

target_include_directories(rnnoise
	PRIVATE SYSTEM
		${CMAKE_CURRENT_SOURCE_DIR}
		"${CMAKE_CURRENT_BINARY_DIR}/generated"
	PUBLIC SYSTEM
		"${RNNOISE_SRC_DIR}/include"
		"${RNNOISE_SRC_DIR}/src"
)

set(RNNOISE_MODEL_DIR "")
set(RNNOISE_MODEL_SRC_FILES_MISSING FALSE)
set(RNNOISE_MODEL_SRC_FILES
	"rnnoise_data.c"
	"rnnoise_data.h"
	"rnnoise_data_little.c"
	"rnnoise_data_little.h"
)

foreach(src_file IN LISTS RNNOISE_MODEL_SRC_FILES)
	if(NOT EXISTS "${PROJECT_SOURCE_DIR}/rnnoise-model/src/${src_file}")
		set(RNNOISE_MODEL_SRC_FILES_MISSING TRUE)
		break()
	endif()
endforeach()

if(RNNOISE_MODEL_SRC_FILES_MISSING)
  file(READ "${RNNOISE_SRC_DIR}/model_version" rnnoise_model_hash)
  string(STRIP ${rnnoise_model_hash} rnnoise_model_hash)
  string(CONCAT rnnoise_model_url "${RNNOISE_MODEL_URL}" "${rnnoise_model_hash}" ".tar.gz")

  FetchContent_Declare(
      rnnoise_model
	  URL      "${rnnoise_model_url}"
	  URL_HASH SHA256=${rnnoise_model_hash}
	  DOWNLOAD_EXTRACT_TIMESTAMP 1
  )

  FetchContent_MakeAvailable(rnnoise_model)
  set(RNNOISE_MODEL_DIR "${rnnoise_model_SOURCE_DIR}")
else()
  set(RNNOISE_MODEL_DIR "${PROJECT_SOURCE_DIR}/rnnoise-model")
endif()

set(RNNOISE_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
file(MAKE_DIRECTORY "${RNNOISE_GENERATED_DIR}")

set(RNNOISE_MODEL_FILES)
set(RNNOISE_GENERATED_FILES)
foreach(src_file IN LISTS RNNOISE_MODEL_SRC_FILES)
	list(APPEND RNNOISE_MODEL_FILES "${RNNOISE_MODEL_DIR}/src/${src_file}")
	list(APPEND RNNOISE_GENERATED_FILES "${RNNOISE_GENERATED_DIR}/${src_file}")
endforeach()

add_custom_command(
	OUTPUT ${RNNOISE_GENERATED_FILES}
    WORKING_DIRECTORY "${RNNOISE_SRC_DIR}"
    COMMAND "${CMAKE_COMMAND}" -E copy
		${RNNOISE_MODEL_FILES}
        "${RNNOISE_GENERATED_DIR}"
    COMMENT "Downloading RNNoise model files"
)

target_sources(rnnoise PRIVATE
	"${RNNOISE_GENERATED_DIR}/rnnoise_data.c"
	"${RNNOISE_SRC_DIR}/src/rnnoise_tables.c"
	"${RNNOISE_SRC_DIR}/src/rnn.c"
	"${RNNOISE_SRC_DIR}/src/pitch.c"
	"${RNNOISE_SRC_DIR}/src/nnet.c"
	"${RNNOISE_SRC_DIR}/src/nnet_default.c"
	"${RNNOISE_SRC_DIR}/src/parse_lpcnet_weights.c"
	"${RNNOISE_SRC_DIR}/src/kiss_fft.c"
	"${RNNOISE_SRC_DIR}/src/denoise.c"
	"${RNNOISE_SRC_DIR}/src/celt_lpc.c"
)

# Build the SSE4.1 and AVX2 variants of the neural network code and select one at runtime based on the CPU.
if(MUMBLE_TARGET_ARCH MATCHES "^(x64|x86_64)$")
	set(RNNOISE_SSE4_1_SRC "${RNNOISE_SRC_DIR}/src/x86/nnet_sse4_1.c")
	set(RNNOISE_AVX2_SRC "${RNNOISE_SRC_DIR}/src/x86/nnet_avx2.c")

	target_sources(rnnoise PRIVATE
		"${RNNOISE_SRC_DIR}/src/x86/x86_dnn_map.c"
		"${RNNOISE_SRC_DIR}/src/x86/x86cpu.c"
		"${RNNOISE_SSE4_1_SRC}"
		"${RNNOISE_AVX2_SRC}"
	)
	target_compile_definitions(rnnoise PRIVATE "RNN_ENABLE_X86_RTCD")
	# vec_avx.h replaces __m256 and related types with macros for its emulation code. In a unity build, they would
	# break the <intrin.h> that x86cpu.c includes with MSVC-compatible compilers.
	set_source_files_properties("${RNNOISE_SRC_DIR}/src/x86/x86cpu.c" PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)

	if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
		# MSVC doesn't define the __SSE*__ macros that RNNoise uses to pick its SIMD code paths.
		# SSE2 is part of the x86-64 baseline.
		target_compile_definitions(rnnoise PRIVATE "OPUS_X86_MAY_HAVE_SSE" "OPUS_X86_MAY_HAVE_SSE2")
		set_source_files_properties("${RNNOISE_SSE4_1_SRC}" PROPERTIES
			COMPILE_DEFINITIONS "OPUS_X86_MAY_HAVE_SSE4_1;__SSSE3__"
		)
		# /arch:AVX2 enables FMA as well, but only defines __AVX__ and __AVX2__.
		set_source_files_properties("${RNNOISE_AVX2_SRC}" PROPERTIES
			COMPILE_OPTIONS "/arch:AVX2"
			COMPILE_DEFINITIONS "OPUS_X86_MAY_HAVE_SSE4_1;__FMA__"
		)
	else()
		if(NOT MSVC)
			target_compile_definitions(rnnoise PRIVATE "CPU_INFO_BY_ASM")
		endif()
		set_source_files_properties("${RNNOISE_SSE4_1_SRC}" PROPERTIES
			COMPILE_OPTIONS "-msse4.1"
		)
		set_source_files_properties("${RNNOISE_AVX2_SRC}" PROPERTIES
			COMPILE_OPTIONS "-mavx;-mfma;-mavx2"
		)
	endif()
endif()

target_disable_warnings(rnnoise)
