#!/usr/bin/env bash
# Inside the container: build, test and run BrowEdit3.
#
#   .devcontainer/browedit.sh build    configure (first time) and build into build-container/
#   .devcontainer/browedit.sh test     build, then run the tests
#   .devcontainer/browedit.sh run      build, then start the editor
#
# The editor runs from ~/browedit3 (a volume of its own, so config.json and imgui.ini
# survive rebuilds), with data/ and docs/ linked from the checkout. In the configuration
# window, pick /ro as the RO folder: that's BROWEDIT_RO_DIR on the host.
set -euo pipefail

repo="$(cd "$(dirname "$0")/.." && pwd)"
build="$repo/build-container"

do_build() {
	if [ ! -f "$build/CMakeCache.txt" ]; then
		cmake -S "$repo" -B "$build" -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
	fi
	cmake --build "$build" -j "$(nproc)"
}

case "${1:-}" in
	build)
		do_build
		;;
	test)
		do_build
		ctest --test-dir "$build" --output-on-failure
		;;
	run)
		shift
		do_build
		run_dir="$HOME/browedit3"
		mkdir -p "$run_dir"
		ln -sfn "$repo/data" "$run_dir/data"
		ln -sfn "$repo/docs" "$run_dir/docs"
		[ -f "$run_dir/imgui.ini" ] || cp "$repo/imgui.ini" "$run_dir/imgui.ini"
		cd "$run_dir"
		exec "$build/browedit3" "$@"
		;;
	*)
		echo "usage: $0 build|test|run" >&2
		exit 2
		;;
esac
