#!/usr/bin/env bash
set -euo pipefail

mkdir -p web/src/worker/wasm

em++ \
  -std=c++20 -O3 -flto -Wall -Wextra -Werror \
  -Iengine/include \
  engine/src/yata_doc.cpp engine/src/binary_codec.cpp engine/wasm_bridge.cpp \
  -sMODULARIZE=1 -sEXPORT_ES6=1 -sENVIRONMENT=worker -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_FUNCTIONS='["_malloc","_free"]' \
  -sEXPORTED_RUNTIME_METHODS='["HEAPU8","HEAPU32"]' \
  -o web/src/worker/wasm/crdt_engine.js
