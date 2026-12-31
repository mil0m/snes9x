#!/usr/bin/env bash
# Build Snes9x on macOS: the Qt front end, the native Cocoa app and the libretro core.
#
#   ./build-mac.sh            # all three
#   ./build-mac.sh qt         # snes9x-qt   -> build/qt/snes9x-qt, and the explorer beside it (needs: brew install qt pkgconf libpng ninja)
#   ./build-mac.sh app        # Snes9x.app  -> build/xcode/Build/Products/Release/Snes9x.app
#   ./build-mac.sh libretro   # core        -> libretro/snes9x_libretro.dylib
#   ./build-mac.sh test       # build + run the corruption engine tests (tests/)
#   ./build-mac.sh asan       # the same tests under AddressSanitizer (build/tests-asan)
#   ./build-mac.sh torture <rom> [seeds=1000] [first=0]   # can a corrupted game break the emulator itself? (#115, build/tests-torture)
#
# Notes for current Xcode:
#  - The project pins MACOSX_DEPLOYMENT_TARGET=10.12, which Xcode 26+ rejects; we override to 12.0.
#  - The bundle is re-signed ad hoc after the build so it launches locally.
#  - shaders.metal needs the Metal Toolchain component; it is downloaded on first run if missing.
set -euo pipefail
cd "$(dirname "$0")"

target="${1:-all}"

submodules() {
  git submodule update --init --recursive \
    external/SPIRV-Cross external/glslang external/vulkan-headers external/cubeb
}

build_app() {
  submodules
  if ! xcrun -f metal >/dev/null 2>&1 || ! xcrun metal --version >/dev/null 2>&1; then
    xcodebuild -downloadComponent MetalToolchain
  fi
  xcodebuild -project macosx/snes9x.xcodeproj -scheme snes9x -configuration Release \
    -derivedDataPath build/xcode \
    CODE_SIGN_IDENTITY=- CODE_SIGNING_REQUIRED=NO ONLY_ACTIVE_ARCH=YES \
    MACOSX_DEPLOYMENT_TARGET=12.0 \
    build | tail -2
  # The app and its embedded framework get different team IDs, so dyld refuses to load it; re-sign as one.
  codesign --force --deep -s - build/xcode/Build/Products/Release/Snes9x.app
  echo "App: $(pwd)/build/xcode/Build/Products/Release/Snes9x.app"
}

build_qt() {
  submodules
  cmake -S qt -B build/qt -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" >/dev/null
  # Quiet when it builds; the compiler's errors when it doesn't.
  if ! out=$(cmake --build build/qt 2>&1); then echo "$out" | grep -v '^\[' >&2; exit 1; fi
  # The headless explorer (#45), optimized, beside the app: Explore on the Moments page runs it.
  cmake -S tests -B build/explore -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" >/dev/null
  if ! out=$(cmake --build build/explore --target snes9x-explore 2>&1); then echo "$out" | grep -v '^\[' >&2; exit 1; fi
  cp build/explore/snes9x-explore build/qt/snes9x-explore
  # Which commit this is: the launcher (tools/make-mac-launcher.sh) rebuilds when HEAD moves on.
  git rev-parse HEAD > build/qt/built-from 2>/dev/null || true
  echo "Qt: $(pwd)/build/qt/snes9x-qt (and snes9x-explore beside it)"
}

# Runs a test binary and shows only the lines matching $1, plus a line if it failed or
# died (a crash prints nothing the filter would keep).
run_filtered() {
  local pattern=$1; shift
  local out rc
  rc=0; out=$("$@" 2>&1) || rc=$?
  echo "$out" | grep -vE "^qt\\.qpa|propagateSizeHints" | grep -E "$pattern" || true
  if [ $rc -ne 0 ]; then echo "$(basename "$1") exited with status $rc" >&2; tests_failed=1; fi
  return 0
}
tests_failed=0

build_test() {
  local qt_prefix=""
  if command -v brew >/dev/null && brew --prefix qt >/dev/null 2>&1; then qt_prefix="$(brew --prefix qt)"; fi
  cmake -S tests -B build/tests -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$qt_prefix" >/dev/null
  if ! out=$(cmake --build build/tests 2>&1); then echo "$out" | grep -v '^\[' >&2; exit 1; fi
  local rc=0
  build/tests/corrupt-tests "$@" || rc=$?
  if [ $rc -ne 0 ]; then echo "corrupt-tests exited with status $rc" >&2; tests_failed=1; fi
  [ $# -eq 0 ] && run_filtered "ERROR|FATAL|values|test cases|Status" build/tests/crowd-tests
  if [ -x build/tests/corrupt-headless-tests ] && [ $# -eq 0 ]; then
    # The core prints ROM info on every load; keep just the test results.
    run_filtered "ERROR|FATAL|values|test cases|Status" build/tests/corrupt-headless-tests
  fi
  if [ -x build/tests/corrupt-qt-tests ] && [ $# -eq 0 ]; then
    # Offscreen; PNGs of the dialogs land in build/tests/shots.
    CORRUPT_SHOTS_DIR=build/tests/shots run_filtered "ERROR|FATAL|CHECK|values|test cases|Status|error" build/tests/corrupt-qt-tests
  fi
  if [ $# -eq 0 ]; then
    # Nothing private in the repo (your .private-words, and anything shaped like a secret).
    run_filtered "FAIL" bash tests/remote/privacy_check_test.sh
    run_filtered "FAIL" bash tests/library/push_test.sh
    tools/privacy_check.sh || tests_failed=1
    # The engine reaches the Snes9x core only through its two glue files (#75).
    run_filtered "FAIL" bash tests/tools/engine_boundary_check_test.sh
    tools/engine_boundary_check.sh || tests_failed=1
    # Viewers (#54) needs nothing of ours at all, so it can be tested and moved by itself.
    tools/engine_boundary_check.sh crowd >/dev/null || { tools/engine_boundary_check.sh crowd; tests_failed=1; }
  fi
  return $tests_failed
}

build_torture() {
  [ -f "${1:-}" ] || { echo "usage: $0 torture <rom> [seeds] [first]" >&2; exit 2; }
  local flags="-fsanitize=address,bounds -fno-sanitize-recover=bounds -fno-omit-frame-pointer"
  cmake -S tests -B build/tests-torture -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_CXX_FLAGS="$flags" \
    -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,bounds" >/dev/null
  if ! out=$(cmake --build build/tests-torture --target corrupt-smoke 2>&1); then echo "$out" | grep -v '^\[' >&2; exit 1; fi
  echo '{"format":1,"name":"none","rules":[]}' > build/tests-torture/none.json
  ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1 nice build/tests-torture/corrupt-smoke "$1" build/tests-torture/none.json 1 60 \
    --torture "${2:-1000}" "${3:-0}" 2> build/tests-torture/last.txt || {
    echo "broke at $(grep '^torture' build/tests-torture/last.txt | tail -1):"; grep -m1 -A12 "ERROR: Addr\|runtime error" build/tests-torture/last.txt; exit 1; }
}

build_asan() {
  local qt_prefix=""
  if command -v brew >/dev/null && brew --prefix qt >/dev/null 2>&1; then qt_prefix="$(brew --prefix qt)"; fi
  cmake -S tests -B build/tests-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DCMAKE_PREFIX_PATH="$qt_prefix" \
    -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer" -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address" >/dev/null
  if ! out=$(cmake --build build/tests-asan 2>&1); then echo "$out" | grep -v '^\[' >&2; exit 1; fi
  run_filtered "AddressSanitizer|test cases|Status" build/tests-asan/corrupt-tests
  run_filtered "AddressSanitizer|test cases|Status" build/tests-asan/crowd-tests
  [ -x build/tests-asan/corrupt-headless-tests ] && run_filtered "AddressSanitizer|test cases|Status" build/tests-asan/corrupt-headless-tests
  [ -x build/tests-asan/corrupt-qt-tests ] && QT_QPA_PLATFORM=offscreen run_filtered "AddressSanitizer|test cases|Status" build/tests-asan/corrupt-qt-tests
  return $tests_failed
}

build_libretro() {
  make -C libretro -j"$(sysctl -n hw.ncpu)" >/dev/null
  echo "Core: $(pwd)/libretro/snes9x_libretro.dylib"
}

case "$target" in
  qt) build_qt ;;
  test) shift; build_test "$@" ;;
  asan) build_asan ;;
  torture) shift; build_torture "$@" ;;
  app) build_app ;;
  libretro) build_libretro ;;
  all) build_qt; build_app; build_libretro ;;
  *) echo "usage: $0 [qt|app|libretro|test|asan|torture|all]" >&2; exit 2 ;;
esac
