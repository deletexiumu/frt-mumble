#!/usr/bin/env bash

set -e
set -x

os=$1
build_type=$2
arch=$3
compiler=$4
workspace=$5


if [[ "$os" == "" || "$build_type" == "" || "$arch" == "" || "$compiler" == "" || "$workspace" == "" ]]; then
	echo "Invalid parameters"
	exit 1
fi

# Turn variables into lowercase
os="${os,,}"
# only consider name up to the hyphen
os=$(echo "$os" | sed 's/-.*//')
build_type="${build_type,,}"
arch="${arch,,}"
compiler="${compiler,,}"


MUMBLE_ENVIRONMENT_DIR="$workspace/build_env"
MUMBLE_ENVIRONMENT_SOURCE="https://github.com/mumble-voip/vcpkg/releases/download/2026-12"
MUMBLE_ENVIRONMENT_COMMIT="5abbb23503"
MUMBLE_ENVIRONMENT_VERSION=""
ADDITIONAL_CMAKE_OPTIONS=""
VCPKG_CMAKE_OPTIONS=""

VCPKG_TARGET_TRIPLET=""
case "$arch" in
	x86_64) VCPKG_TARGET_TRIPLET="x64" ;;
	arm64)  VCPKG_TARGET_TRIPLET="arm64" ;;
	*)
		echo "Unknown architecture '$arch'" >&2
		exit 1
		;;
esac

case "$os" in
	"windows")
		VCPKG_TARGET_TRIPLET="$VCPKG_TARGET_TRIPLET-windows-static-md"
		;;
	"macos")
		VCPKG_TARGET_TRIPLET="$VCPKG_TARGET_TRIPLET-osx"
		;;
	*)
		echo "OS $os is not supported"
		exit 1
		;;
esac

MUMBLE_ENVIRONMENT_VERSION="mumble_env.${VCPKG_TARGET_TRIPLET}.${MUMBLE_ENVIRONMENT_COMMIT}"

if [[ "$RUNNER_ENVIRONMENT" == "self-hosted" && -n "$RUNNER_TOOL_CACHE" ]]; then
	# Own machines keep the build environment and the compiler cache between runs. The tool
	# cache directory survives the clean-up that actions/checkout does in the workspace.
	MUMBLE_ENVIRONMENT_DIR="$RUNNER_TOOL_CACHE/$MUMBLE_ENVIRONMENT_VERSION"
	echo "CCACHE_DIR=$RUNNER_TOOL_CACHE/ccache" >> "$GITHUB_ENV"
	echo "CCACHE_MAXSIZE=5G" >> "$GITHUB_ENV"
	# Keep what CMake downloads at configure time (e.g. the RNNoise model) as well
	ADDITIONAL_CMAKE_OPTIONS="$ADDITIONAL_CMAKE_OPTIONS -DFETCHCONTENT_BASE_DIR=${RUNNER_TOOL_CACHE//\\//}/fetchcontent"
	# With a warm compiler cache all test programs reach the link step at the same time, and
	# a dozen parallel MSVC links of static Qt ran out of memory (LNK1102). Limit the links.
	ADDITIONAL_CMAKE_OPTIONS="$ADDITIONAL_CMAKE_OPTIONS -DCMAKE_JOB_POOLS=link=6 -DCMAKE_JOB_POOL_LINK=link"
	# Cargo builds DeepFilterNet3 and its dependencies from scratch in a new build directory, which took 2-4 minutes.
	# A target directory that stays makes that a check of a few seconds.
	ADDITIONAL_CMAKE_OPTIONS="$ADDITIONAL_CMAKE_OPTIONS -DDEEPFILTERNET_CARGO_TARGET_DIR=${RUNNER_TOOL_CACHE//\\//}/cargo-target"
	if [[ "$os" == "windows" ]]; then
		# Downloading the VC redist installer on every build stalled for up to 15 minutes. A kept copy is
		# used for a week, see CMakeLists.txt.
		ADDITIONAL_CMAKE_OPTIONS="$ADDITIONAL_CMAKE_OPTIONS -DVC_REDIST_CACHE_DIR=${RUNNER_TOOL_CACHE//\\//}/vc_redist"
	fi
fi

if [[ "$build_type" == "static" ]]; then
	ADDITIONAL_CMAKE_OPTIONS="$ADDITIONAL_CMAKE_OPTIONS -Dstatic=ON"

	VCPKG_CMAKE_OPTIONS="-DCMAKE_TOOLCHAIN_FILE='$MUMBLE_ENVIRONMENT_DIR/scripts/buildsystems/vcpkg.cmake'" 
	VCPKG_CMAKE_OPTIONS="$VCPKG_CMAKE_OPTIONS -DVCPKG_TARGET_TRIPLET='$VCPKG_TARGET_TRIPLET'"
fi

case "$compiler" in
	cl|clang-cl)
		cc="$compiler"
		cxx="$compiler"
		;;
	clang)
		cc=clang
		cxx=clang++
		;;
	*)
		echo "Unknown compiler '$compiler'" >&2
		exit 1
		;;
esac

# set environment variables in a way that GitHub Actions understands and preserves
echo "MUMBLE_ARCH=$arch" >> "$GITHUB_ENV"
echo "MUMBLE_CC=$cc" >> "$GITHUB_ENV"
echo "MUMBLE_CXX=$cxx" >> "$GITHUB_ENV"
echo "MUMBLE_ENVIRONMENT_SOURCE=$MUMBLE_ENVIRONMENT_SOURCE" >> "$GITHUB_ENV"
echo "MUMBLE_ENVIRONMENT_DIR=$MUMBLE_ENVIRONMENT_DIR" >> "$GITHUB_ENV"
echo "MUMBLE_ENVIRONMENT_VERSION=$MUMBLE_ENVIRONMENT_VERSION" >> "$GITHUB_ENV"
echo "ADDITIONAL_CMAKE_OPTIONS=$ADDITIONAL_CMAKE_OPTIONS" >> "$GITHUB_ENV"
echo "VCPKG_CMAKE_OPTIONS=$VCPKG_CMAKE_OPTIONS" >> "$GITHUB_ENV"
echo "MUMBLE_VCPKG_TRIPLET=$VCPKG_TARGET_TRIPLET" >> "$GITHUB_ENV"
echo "QT_DEBUG_PLUGINS=1" >> "$GITHUB_ENV"
