#!/usr/bin/env bash

set -e
set -x

source "$( dirname "$0" )/common.sh"

# All of these are already installed on the runner
# choco install cmake ninja vswhere
# Own machines have these installed already (see docs/dev/self-hosted-runners.md)
if ! command -v aria2c > /dev/null || ! command -v 7z > /dev/null; then
	choco install aria2 7zip
fi

verify_required_env_variables_set

make_build_env_available "7z"

# On own machines, these two stay from earlier runs
if [[ ! -x "C:/WixSharp/cscs.exe" ]]; then
	aria2c "https://github.com/oleg-shilo/wixsharp/releases/download/v1.19.0.0/WixSharp.1.19.0.0.7z" --out "WixSharp.7z"
	extract_with_progress "WixSharp.7z" "C:/WixSharp"
fi

if [[ ! -f "C:/vcvars-bash/vcvarsall.sh" ]]; then
	git clone --depth 1 "https://github.com/nathan818fr/vcvars-bash.git" "C:/vcvars-bash"
fi
