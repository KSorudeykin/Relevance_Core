#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Copyright (c) 2026 Kirill Sorudeykin
#
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
#     http://apache.org
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"

if command -v pwsh >/dev/null 2>&1; then
    pwsh -NoProfile -File "${REPO_ROOT}/scripts/win64/format_all_code.ps1"
    exit 0
fi

if command -v python3 >/dev/null 2>&1; then
    python3 "${SCRIPT_DIR}/format_all_code.py"
    exit 0
fi

CLANG_FORMAT="${CLANG_FORMAT:-$(command -v clang-format || true)}"
if [[ -z "${CLANG_FORMAT}" ]]; then
    echo "Error: Neither pwsh, python3, nor clang-format was found in PATH." >&2
    exit 1
fi

mapfile -t ALL_FILES < <(
    find "${REPO_ROOT}/src" "${REPO_ROOT}/examples" "${REPO_ROOT}/tests" "${REPO_ROOT}/docs/guide" \
        -type f \( -name "*.cpp" -o -name "*.hpp" -o -name "*.inl" \) | sort
)

for file in "${ALL_FILES[@]}"; do
    "${CLANG_FORMAT}" -i --style=file "${file}"
done

echo "Formatted ${#ALL_FILES[@]} C++ files using ${CLANG_FORMAT} (--style=file)."
