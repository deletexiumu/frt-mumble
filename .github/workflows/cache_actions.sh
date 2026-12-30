#!/usr/bin/env bash
#
# Copyright The Mumble Developers. All rights reserved.
# Use of this source code is governed by a BSD-style license
# that can be found in the LICENSE file at the root of the
# Mumble source tree or at <https://www.mumble.info/LICENSE>.

# Keeps the actions that this job used in the runner's action archive cache, so that the next job doesn't download
# them again: on the Windows runner that took 4-5 minutes per job. The runner looks for
# $ACTIONS_RUNNER_ACTION_ARCHIVE_CACHE/<owner>_<repo>/<sha>.zip (Windows) or .tar.gz (others), which must hold one
# directory with the action, like GitHub's archives do. See docs/dev/self-hosted-runners.md.
#
# The runner unpacks the actions of a job into _work/_actions/<owner>/<repo>/<ref>. Only actions that are pinned to a
# commit (a 40 digit ref) are cached: a tag or branch can move, and the runner looks the archive up by commit.

set -euo pipefail

cache="${ACTIONS_RUNNER_ACTION_ARCHIVE_CACHE:-}"
if [[ -z "$cache" ]]; then
	echo "ACTIONS_RUNNER_ACTION_ARCHIVE_CACHE isn't set for this runner: nothing to do"
	exit 0
fi

if [[ "$RUNNER_OS" == "Windows" ]]; then
	cache="$(cygpath -u "$cache")"
	actions="$(cygpath -u "$RUNNER_WORKSPACE")/../_actions"
	extension="zip"
else
	actions="$RUNNER_WORKSPACE/../_actions"
	extension="tar.gz"
fi

shopt -s nullglob
for dir in "$actions"/*/*/*/; do
	dir="${dir%/}"
	sha="$(basename "$dir")"
	repo="$(basename "$(dirname "$dir")")"
	owner="$(basename "$(dirname "$(dirname "$dir")")")"

	if ! [[ "$sha" =~ ^[0-9a-f]{40}$ ]]; then
		echo "Not cached: $owner/$repo@$sha isn't pinned to a commit"
		continue
	fi

	archive="$cache/${owner}_${repo}/$sha.$extension"
	if [[ -e "$archive" ]]; then
		continue
	fi

	mkdir -p "$(dirname "$archive")"
	if [[ "$RUNNER_OS" == "Windows" ]]; then
		# Windows' own tar writes zip files, which the runner unpacks on Windows
		"$(cygpath -u "$SYSTEMROOT")/System32/tar.exe" -a -c -f "$(cygpath -w "$archive.tmp.zip")" -C "$(cygpath -w "$(dirname "$dir")")" "$sha"
		mv "$archive.tmp.zip" "$archive"
	else
		tar -czf "$archive.tmp" -C "$(dirname "$dir")" "$sha"
		mv "$archive.tmp" "$archive"
	fi
	echo "Cached $owner/$repo@$sha"
done
