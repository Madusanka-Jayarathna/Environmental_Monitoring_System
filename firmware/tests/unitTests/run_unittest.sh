#!/usr/bin/env bash
# Standalone unit test runner for firmware host unit tests.
# Streams per-test PASS/FAIL status in O(1) memory and prints overall PASS/FAIL at the end.

set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
LOG_FILE="$(mktemp)"
trap 'rm -f "${LOG_FILE}"' EXIT

mkdir -p "${BUILD_DIR}"
cd "${BUILD_DIR}" || exit 1

if ! cmake .. -DCMAKE_BUILD_TYPE=Debug -DENABLE_COVERAGE=ON >"${BUILD_DIR}/build.log" 2>&1; then
    cat "${BUILD_DIR}/build.log"
    echo "FAIL"
    exit 1
fi

if ! make -j >>"${BUILD_DIR}/build.log" 2>&1; then
    cat "${BUILD_DIR}/build.log"
    echo "FAIL"
    exit 1
fi

./run_unit_tests 2>&1 | tee "${LOG_FILE}" | awk '
    /^\[[[:space:]]*(OK|FAIL)[[:space:]]*\]/ {
        if ($0 ~ /^\[[[:space:]]*OK[[:space:]]*\]/) {
            sub(/^\[[[:space:]]*OK[[:space:]]*\][[:space:]]+/, "")
            printf "%s : PASS\n", $0
        } else {
            sub(/^\[[[:space:]]*FAIL[[:space:]]*\][[:space:]]+/, "")
            printf "%s : FAIL\n", $0
        }
        fflush()
    }
'
STATUS=${PIPESTATUS[0]}

if [ ${STATUS} -eq 0 ]; then
    echo "PASS"
    exit 0
else
    cat "${LOG_FILE}"
    echo "FAIL"
    exit ${STATUS}
fi
