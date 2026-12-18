import createCrdtModule from './wasm/crdt_engine.js';

export interface ZorvStats {
  activeChars: number;
  tombstoneChars: number;
  blockCount: number;
  pendingOps: number;
  rawBytes: number;
  compressedBytes: number;
}

export interface ZorvDocOptions {
  wasmBytes?: Uint8Array;
}

interface CrdtWasmModule {
  HEAPU8: Uint8Array;
  HEAPU32: Uint32Array;
  _doc_alloc(bytes: number): number;
  _doc_free(ptr: number): void;
  _doc_create(clientId: bigint): number;
  _doc_destroy(handle: number): void;
  _doc_local_insert(handle: number, index: number, utf8Ptr: number, len: number): number;
  _doc_local_delete(handle: number, index: number, len: number): number;
  _doc_get_state_vector(handle: number): number;
  _doc_encode_delta(handle: number, remoteSvPtr: number, svLen: number): number;
  _doc_apply_delta(handle: number, dataPtr: number, len: number): number;
  _doc_get_out_ptr(handle: number): number;
  _doc_get_text(handle: number): number;
  _doc_get_text_ptr(handle: number): number;
  _doc_get_stats(handle: number, outStatsPtr: number): void;
  _doc_undo(handle: number): number;
  _doc_redo(handle: number): number;
  _doc_can_undo(handle: number): number;
  _doc_can_redo(handle: number): number;
  _doc_compact_snapshot(handle: number): number;
  _doc_apply_compact_snapshot(handle: number, dataPtr: number, len: number): number;
}

const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder();

let sharedModulePromise: Promise<CrdtWasmModule> | null = null;

const createModule = createCrdtModule as unknown as (
  moduleArg?: Record<string, unknown>,
) => Promise<CrdtWasmModule>;

async function loadWasmModule(options?: ZorvDocOptions): Promise<CrdtWasmModule> {
  if (options?.wasmBytes) {
    const bytes = options.wasmBytes;
    return await createModule({
      instantiateWasm(
        imports: WebAssembly.Imports,
        successCallback: (inst: WebAssembly.Instance, mod: WebAssembly.Module) => void,
      ) {
        void WebAssembly.instantiate(bytes.buffer as ArrayBuffer, imports).then(({ instance, module }) => {
          successCallback(instance, module);
        });
        return {};
      },
    });
  }

  if (sharedModulePromise === null) {
    sharedModulePromise = (async () => {
      const isNode =
        typeof process !== 'undefined' &&
        typeof process.versions === 'object' &&
        typeof process.versions.node === 'string';

      if (isNode) {
        const [{ readFileSync }, { fileURLToPath }] = await Promise.all([
          import('node:fs'),
          import('node:url'),
        ]);
        const wasmPath = fileURLToPath(new URL('./wasm/crdt_engine.wasm', import.meta.url));
        const wasmBytes = readFileSync(wasmPath);
        return await createModule({
          instantiateWasm(
            imports: WebAssembly.Imports,
            successCallback: (inst: WebAssembly.Instance, mod: WebAssembly.Module) => void,
          ) {
            void WebAssembly.instantiate(wasmBytes, imports).then(({ instance, module }) => {
              successCallback(instance, module);
            });
            return {};
          },
        });
      }

      return (await createCrdtModule()) as CrdtWasmModule;
    })();
  }

  return sharedModulePromise;
}

function randomClientId(): bigint {
  const bytes = new Uint8Array(8);
  crypto.getRandomValues(bytes);
  let id = 0n;
  for (const b of bytes) {
    id = (id << 8n) | BigInt(b);
  }
  return id === 0n ? 1n : id;
}

export class ZorvDoc {
  private readonly mod: CrdtWasmModule;
  private handle: number;

  private constructor(mod: CrdtWasmModule, handle: number) {
    this.mod = mod;
    this.handle = handle;
  }

  static async create(
    clientId?: number | bigint | string,
    options?: ZorvDocOptions,
  ): Promise<ZorvDoc> {
    const mod = await loadWasmModule(options);
    const id = clientId !== undefined ? BigInt(clientId) : randomClientId();
    const handle = mod._doc_create(id);
    if (handle === 0) {
      throw new Error('Failed to create ZorvDoc instance');
    }
    return new ZorvDoc(mod, handle);
  }

  private ensureHandle(): number {
    if (this.handle === 0) {
      throw new Error('ZorvDoc has been destroyed');
    }
    return this.handle;
  }

  private readOutBuffer(len: number): Uint8Array {
    if (len === 0) {
      return new Uint8Array(0);
    }
    const ptr = this.mod._doc_get_out_ptr(this.handle);
    if (ptr === 0) {
      return new Uint8Array(0);
    }
    return this.mod.HEAPU8.slice(ptr, ptr + len);
  }

  insert(index: number, text: string): Uint8Array {
    const handle = this.ensureHandle();
    const encoded = textEncoder.encode(text);
    if (encoded.byteLength === 0) {
      return new Uint8Array(0);
    }
    const ptr = this.mod._doc_alloc(encoded.byteLength);
    if (ptr === 0) {
      throw new Error('WASM allocation failed');
    }
    try {
      this.mod.HEAPU8.set(encoded, ptr);
      const outLen = this.mod._doc_local_insert(handle, index, ptr, encoded.byteLength);
      return this.readOutBuffer(outLen);
    } finally {
      this.mod._doc_free(ptr);
    }
  }

  delete(index: number, len: number): Uint8Array {
    const handle = this.ensureHandle();
    if (len <= 0) {
      return new Uint8Array(0);
    }
    const outLen = this.mod._doc_local_delete(handle, index, len);
    return this.readOutBuffer(outLen);
  }

  getText(): string {
    const handle = this.ensureHandle();
    const len = this.mod._doc_get_text(handle);
    if (len === 0) {
      return '';
    }
    const ptr = this.mod._doc_get_text_ptr(handle);
    if (ptr === 0) {
      return '';
    }
    return textDecoder.decode(this.mod.HEAPU8.subarray(ptr, ptr + len));
  }

  getStateVector(): Uint8Array {
    const handle = this.ensureHandle();
    const outLen = this.mod._doc_get_state_vector(handle);
    return this.readOutBuffer(outLen);
  }

  encodeDelta(remoteSv?: Uint8Array): Uint8Array {
    const handle = this.ensureHandle();
    if (!remoteSv || remoteSv.byteLength === 0) {
      const outLen = this.mod._doc_encode_delta(handle, 0, 0);
      return this.readOutBuffer(outLen);
    }
    const ptr = this.mod._doc_alloc(remoteSv.byteLength);
    if (ptr === 0) {
      throw new Error('WASM allocation failed');
    }
    try {
      this.mod.HEAPU8.set(remoteSv, ptr);
      const outLen = this.mod._doc_encode_delta(handle, ptr, remoteSv.byteLength);
      return this.readOutBuffer(outLen);
    } finally {
      this.mod._doc_free(ptr);
    }
  }

  applyDelta(delta: Uint8Array): number {
    const handle = this.ensureHandle();
    if (delta.byteLength === 0) {
      return 0;
    }
    const ptr = this.mod._doc_alloc(delta.byteLength);
    if (ptr === 0) {
      throw new Error('WASM allocation failed');
    }
    try {
      this.mod.HEAPU8.set(delta, ptr);
      return this.mod._doc_apply_delta(handle, ptr, delta.byteLength);
    } finally {
      this.mod._doc_free(ptr);
    }
  }

  getStats(): ZorvStats {
    const handle = this.ensureHandle();
    const ptr = this.mod._doc_alloc(24);
    if (ptr === 0) {
      throw new Error('WASM allocation failed');
    }
    try {
      this.mod._doc_get_stats(handle, ptr);
      const base = ptr >>> 2;
      return {
        activeChars: this.mod.HEAPU32[base],
        tombstoneChars: this.mod.HEAPU32[base + 1],
        blockCount: this.mod.HEAPU32[base + 2],
        pendingOps: this.mod.HEAPU32[base + 3],
        rawBytes: this.mod.HEAPU32[base + 4],
        compressedBytes: this.mod.HEAPU32[base + 5],
      };
    } finally {
      this.mod._doc_free(ptr);
    }
  }

  undo(): Uint8Array {
    const handle = this.ensureHandle();
    const outLen = this.mod._doc_undo(handle);
    return this.readOutBuffer(outLen);
  }

  redo(): Uint8Array {
    const handle = this.ensureHandle();
    const outLen = this.mod._doc_redo(handle);
    return this.readOutBuffer(outLen);
  }

  canUndo(): boolean {
    const handle = this.ensureHandle();
    return this.mod._doc_can_undo(handle) !== 0;
  }

  canRedo(): boolean {
    const handle = this.ensureHandle();
    return this.mod._doc_can_redo(handle) !== 0;
  }

  compactSnapshot(): Uint8Array {
    const handle = this.ensureHandle();
    const outLen = this.mod._doc_compact_snapshot(handle);
    return this.readOutBuffer(outLen);
  }

  applyCompactSnapshot(snapshot: Uint8Array): boolean {
    const handle = this.ensureHandle();
    if (snapshot.byteLength === 0) {
      return false;
    }
    const ptr = this.mod._doc_alloc(snapshot.byteLength);
    if (ptr === 0) {
      throw new Error('WASM allocation failed');
    }
    try {
      this.mod.HEAPU8.set(snapshot, ptr);
      return this.mod._doc_apply_compact_snapshot(handle, ptr, snapshot.byteLength) !== 0;
    } finally {
      this.mod._doc_free(ptr);
    }
  }

  destroy(): void {
    if (this.handle !== 0) {
      this.mod._doc_destroy(this.handle);
      this.handle = 0;
    }
  }
}

export interface ZorvWorkerClient {
  init(clientId: number | bigint | string): Promise<void>;
  insert(index: number, text: string): Promise<Uint8Array>;
  delete(index: number, len: number): Promise<Uint8Array>;
  getText(): Promise<string>;
  getStateVector(): Promise<Uint8Array>;
  encodeDelta(remoteSv?: Uint8Array): Promise<Uint8Array>;
  applyDelta(delta: Uint8Array): Promise<number>;
  getStats(): Promise<ZorvStats>;
  undo(): Promise<Uint8Array>;
  redo(): Promise<Uint8Array>;
  destroy(): Promise<void>;
  terminate(): void;
}

export function createZorvWorkerClient(worker: Worker): ZorvWorkerClient {
  let reqId = 0;
  const pending = new Map<number, { resolve: (val: unknown) => void; reject: (err: Error) => void }>();

  worker.addEventListener('message', (event: MessageEvent<{ id?: number; type: string; error?: string; [k: string]: unknown }>) => {
    const res = event.data;
    if (typeof res?.id !== 'number') {
      return;
    }
    const entry = pending.get(res.id);
    if (!entry) {
      return;
    }
    pending.delete(res.id);
    if (res.type === 'error') {
      entry.reject(new Error(res.error ?? 'Worker error'));
    } else {
      entry.resolve(res);
    }
  });

  function call<T>(req: Record<string, unknown>, transfer?: Transferable[]): Promise<T> {
    const id = ++reqId;
    return new Promise<T>((resolve, reject) => {
      pending.set(id, { resolve: (v) => resolve(v as T), reject });
      worker.postMessage({ ...req, id }, transfer ?? []);
    });
  }

  return {
    async init(clientId) {
      await call({ type: 'init', clientId });
    },
    async insert(index, text) {
      const res = await call<{ delta: Uint8Array }>({ type: 'localInsert', index, text });
      return res.delta;
    },
    async delete(index, len) {
      const res = await call<{ delta: Uint8Array }>({ type: 'localDelete', index, len });
      return res.delta;
    },
    async getText() {
      const res = await call<{ text: string }>({ type: 'getText' });
      return res.text;
    },
    async getStateVector() {
      const res = await call<{ stateVector: Uint8Array }>({ type: 'getStateVector' });
      return res.stateVector;
    },
    async encodeDelta(remoteSv = new Uint8Array(0)) {
      const res = await call<{ delta: Uint8Array }>({ type: 'getDeltaForStateVector', stateVector: remoteSv });
      return res.delta;
    },
    async applyDelta(delta) {
      const res = await call<{ integrated: number }>({ type: 'applyDelta', delta });
      return res.integrated;
    },
    async getStats() {
      const res = await call<{ stats: ZorvStats }>({ type: 'getStats' });
      return res.stats;
    },
    async undo() {
      const res = await call<{ delta: Uint8Array }>({ type: 'undo' });
      return res.delta;
    },
    async redo() {
      const res = await call<{ delta: Uint8Array }>({ type: 'redo' });
      return res.delta;
    },
    async destroy() {
      await call({ type: 'destroy' });
    },
    terminate() {
      pending.clear();
      worker.terminate();
    },
  };
}
