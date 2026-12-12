# Zorv (`crdt-studio`)

Local-first peer-to-peer collaborative code and Markdown studio.

## Architecture & Core Principles

- **Local-first P2P**: Collaborative editing with peer-to-peer synchronization and local persistence.
- **Zero External CRDT Libraries**: Custom CRDT implementation with **no** `Yjs`, `Automerge`, or `Loro` in production code (`engine/`, `signaling/`, `web/`). `Yjs` is permitted only in `benchmarks/` for comparative benchmarking.
- **Pure C++20 Engine**: Core CRDT engine in `engine/` with zero web or browser dependencies, compiled to WebAssembly via Emscripten with ES6 module output.
- **Compact Binary Wire Format**: Custom varint/little-endian binary encoding for operations and State Vectors (no JSON over the wire for edits or synchronization payloads).
- **Strict Quality Gates**: Clean, uncommented C++20 code compiled with `-Wall -Wextra -Werror`, mandatory property-based fuzz testing prior to UI work, and phase-gated verification.

See [GEMINI.md](./GEMINI.md) for the complete list of engineering constraints.

## Repository Layout

- `engine/` — Pure C++20 core CRDT engine, CMake build configuration, and test suites.
- `signaling/` — Stateless WebSocket SDP/ICE relay server.
- `web/` — Vite + TypeScript frontend, CodeMirror 6 integration, Web Worker, and IndexedDB persistence.
- `benchmarks/` — Performance and size benchmarks (sole location where `Yjs` is allowed for comparison).
