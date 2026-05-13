#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$ROOT"

NO_TORCH_CHECK=0
for arg in "$@"; do
  if [ "$arg" = "--no-torch-check" ]; then
    NO_TORCH_CHECK=1
  fi
done

mkdir -p dist

if ! command -v xxd >/dev/null 2>&1; then
  echo "error: xxd not found (install vim package / Xcode CLT)" >&2
  exit 1
fi

PYTHON_BIN="${PYTHON:-}"

if [ -z "${PYTHON_BIN}" ] && [ -n "${VIRTUAL_ENV:-}" ]; then
  if [ -x "${VIRTUAL_ENV}/bin/python" ]; then
    PYTHON_BIN="${VIRTUAL_ENV}/bin/python"
  elif [ -x "${VIRTUAL_ENV}/bin/python3" ]; then
    PYTHON_BIN="${VIRTUAL_ENV}/bin/python3"
  fi
fi

if [ -z "${PYTHON_BIN}" ] && [ -d "$HOME/torch-env" ]; then
  PYTHON_BIN="$HOME/torch-env/bin/python3"
fi

if [ -z "${PYTHON_BIN}" ]; then
  PYTHON_BIN="python3"
fi

if ! command -v "${PYTHON_BIN}" >/dev/null 2>&1; then
  echo "error: python not found: ${PYTHON_BIN}" >&2
  exit 1
fi

if ! "${PYTHON_BIN}" -c "import sysconfig; print(sysconfig.get_config_var('LDVERSION') or '')" >/dev/null 2>&1; then
  echo "error: python is not usable: ${PYTHON_BIN}" >&2
  exit 1
fi

if [ "$NO_TORCH_CHECK" -eq 0 ] && ! "${PYTHON_BIN}" -c "import torch" >/dev/null 2>&1; then
  echo "error: torch is not installed for: ${PYTHON_BIN}" >&2
  echo "Fix:" >&2
  echo "  ${PYTHON_BIN} -m pip install -r requirements.txt" >&2
  echo "Or (not recommended): ./build.sh --no-torch-check" >&2
  exit 1
fi

export PYTHON="${PYTHON_BIN}"

# If the user didn't already export VIRTUAL_ENV, infer it from the selected interpreter.
# This helps the embedded interpreter locate site-packages at runtime when appropriate.
if [ -z "${VIRTUAL_ENV:-}" ]; then
  VENV_CANDIDATE="$("${PYTHON_BIN}" -c 'import os, sys; print(sys.prefix)' 2>/dev/null || true)"
  if [ -n "${VENV_CANDIDATE}" ] && [ -f "${VENV_CANDIDATE}/pyvenv.cfg" ]; then
    export VIRTUAL_ENV="${VENV_CANDIDATE}"
  fi
fi

# Regenerate embed flags from THIS interpreter (critical: don't mix venv python with system python3-config).
"${PYTHON_BIN}" scripts/emit_python_embed_flags.py python_embed_flags.mk chat_py_site_packages.h

make -B

cp -f chat_app dist/chat_app
cp -f requirements.txt dist/requirements.txt
cp -f README.md dist/README.md

echo "Built: dist/chat_app"
