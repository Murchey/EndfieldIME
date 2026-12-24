#!/bin/bash
set -eu
cd "$(dirname "$0")"
if [[ ! -x /usr/bin/ruby ]]; then
  echo "缺少系统 Ruby，请按 README 手动安装主题。" >&2
  exit 1
fi
exec /usr/bin/ruby lib/install.rb
