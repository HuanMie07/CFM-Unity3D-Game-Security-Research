#!/bin/sh
# Keep stdin available for the launcher's card and run-mode prompts.
set -eu
CFM_SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
exec python3 "$CFM_SCRIPT_DIR/run_device.py" "$@"
