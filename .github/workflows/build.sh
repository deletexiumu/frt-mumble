#!/usr/bin/env bash

set -e
set -x

os=$1
build_type=$2
arch=$3

# Turn variables into lowercase
os="${os,,}"
# only consider name up to the hyphen
os=$(echo "$os" | sed 's/-.*//')
build_type="${build_type,,}"
arch="${arch,,}"


OS_SPECIFIC_CMAKE_OPTIONS=""

if ! [[ "$build_type" = "static" ]]; then
	OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -DCMAKE_PROJECT_TOP_LEVEL_INCLUDES=cmake/mumble_dependency_provider.cmake"
fi

case "$os" in
	"windows")
		if ! [[ "$arch" = "x86_64" ]]; then
			echo "Unsupported architecture '$arch'"
			exit 1
		fi

		eval "$( "C:/vcvars-bash/vcvarsall.sh" x64 )"

		PATH="$PATH:/C/WixSharp"
		echo "PATH=$(cygpath --windows --path "$PATH")" >> "$GITHUB_ENV"

		OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -Dpackaging=ON"
		OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -Dasio=ON"
		OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -Dg15=ON"

		# Only releases need the installer in every language: it took 3 of the build's minutes
		if [[ "$MUMBLE_RELEASE_BUILD" != "ON" ]]; then
			OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -Dinstaller-languages=OFF"
		fi

		if [[ "$MUMBLE_SKIP_MSI_REBUILD" = "ON" ]]; then
			OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -Dskip-msi-rebuild=ON"
		fi

		if [[ -n "$MUMBLE_USE_ELEVATION" ]]; then
			OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -Delevation=ON"
		fi
		;;
	"macos")
		OS_SPECIFIC_CMAKE_OPTIONS="$OS_SPECIFIC_CMAKE_OPTIONS -DCMAKE_OSX_ARCHITECTURES=$arch"
		;;
	*)
		echo "OS $os is not supported"
		exit 1
		;;
esac


buildDir="${GITHUB_WORKSPACE}/build"

mkdir -p "$buildDir"

cd "$buildDir"

# Run cmake with all necessary options
cmake -G Ninja \
	  -S "$GITHUB_WORKSPACE" \
	  -DCMAKE_BUILD_TYPE=$BUILD_TYPE \
	  -DBUILD_NUMBER=$MUMBLE_BUILD_NUMBER \
	  -DCMAKE_C_COMPILER=$MUMBLE_CC \
	  -DCMAKE_CXX_COMPILER=$MUMBLE_CXX \
	  $OS_SPECIFIC_CMAKE_OPTIONS \
	  $CMAKE_OPTIONS \
      -DCMAKE_UNITY_BUILD=ON \
	  -Ddisplay-install-paths=ON \
	  $ADDITIONAL_CMAKE_OPTIONS \
	  $VCPKG_CMAKE_OPTIONS

# Actually build
cmake --build . --config $BUILD_TYPE

if [[ "$os" = "macos" ]]; then
	# Build the .dmg file
	cd ..
	RELEASE_VERSION="$(./scripts/mumble-version.py).${MUMBLE_BUILD_NUMBER}"
	SIGN_OPTIONS=()
	if [[ -n "$MUMBLE_MAC_SIGN_IDENTITY" ]]; then
		SIGN_OPTIONS=(--sign-identity "$MUMBLE_MAC_SIGN_IDENTITY")
	fi
	./macx/scripts/osxdist.py --version ${RELEASE_VERSION} --source-dir . --binary-dir "$buildDir" "${SIGN_OPTIONS[@]}"
fi
