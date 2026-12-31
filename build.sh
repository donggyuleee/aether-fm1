#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
BASE="$ROOT/vendor/fm1-base"
if [ -d "$ROOT/base" ]; then
    BASE="$ROOT/base"
fi
PY="python3"
if [ -x "/Users/dklee/opt/anaconda3/bin/python3" ]; then
    PY="/Users/dklee/opt/anaconda3/bin/python3"
fi
if [ -n "${PYTHON:-}" ]; then
    PY="$PYTHON"
fi
# Use Barlow TTF when Pillow has FriBiDi/raqm (e.g. Linux CI), else Terminus BDF (zero extra installs on Mac)
if [ -z "${X0X_FONTSET:-}" ]; then
    if ! "$PY" -c "from PIL import features; raise SystemExit(0 if features.check('raqm') else 1)" 2>/dev/null; then
        export X0X_FONTSET=terminus
    fi
fi
exec "$PY" "$BASE/tools/build.py" "$ROOT/app" "$@"
