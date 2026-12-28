#!/usr/bin/env bash
# One-command host-side verification: everything that does not need the
# physical S3/WROOM32 hardware. Run before every commit in the repair loop.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

./tools/run_host_tests.sh --strict
./tools/run_host_tests.sh --strict --asan
./tools/run_host_tests.sh --strict --ubsan
python3 -m pytest -q tools/test_s3_gate_assert.py

# The web UI is built and tested with the Node release named in web/.nvmrc
# (its tests fail on other major versions). If nvm has that release, use it.
WANT_NODE="$(tr -d '[:space:]' < web/.nvmrc)"
if [ -s "${NVM_DIR:-$HOME/.nvm}/nvm.sh" ]; then
    set +u
    # shellcheck disable=SC1091
    . "${NVM_DIR:-$HOME/.nvm}/nvm.sh"
    nvm use "$WANT_NODE" >/dev/null 2>&1 || true
    set -u
fi

if command -v npm >/dev/null 2>&1; then
    HAVE_NODE="$(node --version)"
    if [ "${HAVE_NODE#v}" != "$WANT_NODE" ] &&
       [ "$(echo "${HAVE_NODE#v}" | cut -d. -f1)" != "$(echo "$WANT_NODE" | cut -d. -f1)" ]; then
        echo "verify_host.sh: Node $HAVE_NODE found, but the web UI needs Node $WANT_NODE (web/.nvmrc). Install it (nvm install $WANT_NODE) and run again." >&2
        exit 1
    fi
    echo "verify_host.sh: web build/test with node $HAVE_NODE, npm $(npm --version)"
    # A clean install from the lockfile, never a repair of it.
    (cd web && npm ci && npm test && npm run build)
else
    echo "verify_host.sh: npm not found — skipping web build/test (install Node $WANT_NODE to run them)" >&2
fi
