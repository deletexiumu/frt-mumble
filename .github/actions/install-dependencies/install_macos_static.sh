#!/usr/bin/env bash

set -e
set -x

source "$( dirname "$0" )/common.sh"

verify_required_env_variables_set

# Only install what's missing: on own machines, everything is there after the first run
missing=()
for formula in coreutils aria2 gnu-tar xz; do
	brew list "$formula" > /dev/null 2>&1 || missing+=("$formula")
done
if [[ "${#missing[@]}" -gt 0 ]]; then
	HOMEBREW_NO_AUTO_UPDATE=1 brew install "${missing[@]}"
fi

make_build_env_available "tar.xz"

