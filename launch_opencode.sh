#!/usr/bin/env bash
# 打开本项目的 OpenCode 会话（技术路线确定：Track 1 / Rust / 实验 0–11）
set -euo pipefail

SESSION_ID="ses_d6968746dffe39vB5z05kT7wHG"
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

if command -v opencode >/dev/null 2>&1; then
    OPENCODE="$(command -v opencode)"
elif [ -x "$HOME/.opencode/bin/opencode" ]; then
    OPENCODE="$HOME/.opencode/bin/opencode"
else
    echo "找不到 opencode 可执行文件" >&2
    exit 1
fi

exec "$OPENCODE" --session "$SESSION_ID" "$PROJECT_DIR" "$@"
