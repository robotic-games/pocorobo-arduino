#!/usr/bin/env bash
# PocoGamepadDecoder のホストテスト(素の g++・ESP-IDF 不要)
# 本体リポジトリの test/host/test_gamepad_decoder.cpp を include とクラス名だけ書き換えて流用している。
set -euo pipefail
cd "$(dirname "$0")"
SRC="$(cd ../../libraries/Pocorobo/src && pwd)"
g++ -std=c++2b -Wall -Wextra -Werror -I. -I"$SRC" \
  test_main.cpp test_gamepad_decoder.cpp "$SRC/PocoGamepadDecoder.cpp" \
  -o gamepad_test
./gamepad_test
