#!/usr/bin/env bash
# Standalone unit test runner for backend/tests/unitTests.
# Streams per-test PASS/FAIL status in O(1) memory and prints overall PASS/FAIL at the end.

set -o pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BACKEND_DIR="$(cd "${SCRIPT_DIR}/../.." && pwd)"
LOG_FILE="$(mktemp)"
trap 'rm -f "${LOG_FILE}"' EXIT

run_pytest() {
    if command -v pytest >/dev/null 2>&1; then
        (cd "${BACKEND_DIR}" && PYTHONPATH=. pytest tests/unitTests -v 2>&1)
    elif [ -x "${BACKEND_DIR}/.venv/bin/python" ] && "${BACKEND_DIR}/.venv/bin/python" -m pytest --version >/dev/null 2>&1; then
        (cd "${BACKEND_DIR}" && PYTHONPATH=. "${BACKEND_DIR}/.venv/bin/python" -m pytest tests/unitTests -v 2>&1)
    elif command -v docker >/dev/null 2>&1 && docker ps --format '{{.Names}}' | grep -q '^env_mon_api$'; then
        docker exec env_mon_api pytest tests/unitTests -v 2>&1
    else
        echo "ERROR: pytest not found locally and env_mon_api container is not running."
        return 1
    fi
}

run_pytest | tee "${LOG_FILE}" | awk '
    /^tests\/unitTests\/.* (PASSED|FAILED|ERROR)/ {
        status = ($2 == "PASSED") ? "PASS" : "FAIL"
        printf "%s : %s\n", $1, status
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
