import createCrdtModule from './wasm/crdt_engine.js';

export interface DocStats {
    activeChars: number;
    tombstoneChars: number;
    blockCount: number;
    pendingOps: number;
    rawBytes: number;
    compressedBytes: number;
}

export type WorkerRequest =
    | { id?: number | string; type: 'init'; clientId: number | bigint | string }
    | { id?: number | string; type: 'localInsert'; index: number; text: string }
    | { id?: number | string; type: 'localDelete'; index: number; len: number }
    | { id?: number | string; type: 'applyDelta'; delta: Uint8Array }
    | { id?: number | string; type: 'getDeltaForStateVector'; stateVector: Uint8Array }
    | { id?: number | string; type: 'getStateVector' }
    | { id?: number | string; type: 'getText' }
    | { id?: number | string; type: 'getStats' }
    | { id?: number | string; type: 'destroy' };

export type WorkerResponse =
    | { id?: number | string; type: 'init'; ok: true }
    | { id?: number | string; type: 'localInsert'; delta: Uint8Array }
    | { id?: number | string; type: 'localDelete'; delta: Uint8Array }
    | { id?: number | string; type: 'applyDelta'; integrated: number }
    | { id?: number | string; type: 'getDeltaForStateVector'; delta: Uint8Array }
    | { id?: number | string; type: 'getStateVector'; stateVector: Uint8Array }
    | { id?: number | string; type: 'getText'; text: string }
    | { id?: number | string; type: 'getStats'; stats: DocStats }
    | { id?: number | string; type: 'destroy'; ok: true }
    | { id?: number | string; type: 'error'; error: string };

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
}

const textEncoder = new TextEncoder();
const textDecoder = new TextDecoder();

let wasmModule: CrdtWasmModule | null = null;
let docHandle = 0;

async function ensureModule(): Promise<CrdtWasmModule> {
    if (wasmModule === null) {
        wasmModule = (await createCrdtModule()) as CrdtWasmModule;
    }
    return wasmModule;
}

function requireDoc(): { mod: CrdtWasmModule; handle: number } {
    if (wasmModule === null || docHandle === 0) {
        throw new Error('CRDT document not initialized');
    }
    return { mod: wasmModule, handle: docHandle };
}

function readOutBuffer(mod: CrdtWasmModule, handle: number, len: number): Uint8Array {
    if (len === 0) {
        return new Uint8Array(0);
    }
    const ptr = mod._doc_get_out_ptr(handle);
    if (ptr === 0) {
        return new Uint8Array(0);
    }
    return mod.HEAPU8.slice(ptr, ptr + len);
}

async function handleRequest(req: WorkerRequest): Promise<{ response: WorkerResponse; transfer?: Transferable[] }> {
    switch (req.type) {
        case 'init': {
            const mod = await ensureModule();
            if (docHandle !== 0) {
                mod._doc_destroy(docHandle);
                docHandle = 0;
            }
            docHandle = mod._doc_create(BigInt(req.clientId));
            return { response: { id: req.id, type: 'init', ok: true } };
        }
        case 'localInsert': {
            const { mod, handle } = requireDoc();
            const encoded = textEncoder.encode(req.text);
            if (encoded.byteLength === 0) {
                const delta = new Uint8Array(0);
                return { response: { id: req.id, type: 'localInsert', delta }, transfer: [delta.buffer] };
            }
            const ptr = mod._doc_alloc(encoded.byteLength);
            if (ptr === 0) {
                throw new Error('WASM allocation failed');
            }
            try {
                mod.HEAPU8.set(encoded, ptr);
                const outLen = mod._doc_local_insert(handle, req.index, ptr, encoded.byteLength);
                const delta = readOutBuffer(mod, handle, outLen);
                return { response: { id: req.id, type: 'localInsert', delta }, transfer: [delta.buffer] };
            } finally {
                mod._doc_free(ptr);
            }
        }
        case 'localDelete': {
            const { mod, handle } = requireDoc();
            const outLen = mod._doc_local_delete(handle, req.index, req.len);
            const delta = readOutBuffer(mod, handle, outLen);
            return { response: { id: req.id, type: 'localDelete', delta }, transfer: [delta.buffer] };
        }
        case 'applyDelta': {
            const { mod, handle } = requireDoc();
            if (req.delta.byteLength === 0) {
                return { response: { id: req.id, type: 'applyDelta', integrated: 0 } };
            }
            const ptr = mod._doc_alloc(req.delta.byteLength);
            if (ptr === 0) {
                throw new Error('WASM allocation failed');
            }
            try {
                mod.HEAPU8.set(req.delta, ptr);
                const integrated = mod._doc_apply_delta(handle, ptr, req.delta.byteLength);
                return { response: { id: req.id, type: 'applyDelta', integrated } };
            } finally {
                mod._doc_free(ptr);
            }
        }
        case 'getDeltaForStateVector': {
            const { mod, handle } = requireDoc();
            if (req.stateVector.byteLength === 0) {
                const outLen = mod._doc_encode_delta(handle, 0, 0);
                const delta = readOutBuffer(mod, handle, outLen);
                return { response: { id: req.id, type: 'getDeltaForStateVector', delta }, transfer: [delta.buffer] };
            }
            const ptr = mod._doc_alloc(req.stateVector.byteLength);
            if (ptr === 0) {
                throw new Error('WASM allocation failed');
            }
            try {
                mod.HEAPU8.set(req.stateVector, ptr);
                const outLen = mod._doc_encode_delta(handle, ptr, req.stateVector.byteLength);
                const delta = readOutBuffer(mod, handle, outLen);
                return { response: { id: req.id, type: 'getDeltaForStateVector', delta }, transfer: [delta.buffer] };
            } finally {
                mod._doc_free(ptr);
            }
        }
        case 'getStateVector': {
            const { mod, handle } = requireDoc();
            const outLen = mod._doc_get_state_vector(handle);
            const stateVector = readOutBuffer(mod, handle, outLen);
            return { response: { id: req.id, type: 'getStateVector', stateVector }, transfer: [stateVector.buffer] };
        }
        case 'getText': {
            const { mod, handle } = requireDoc();
            const len = mod._doc_get_text(handle);
            if (len === 0) {
                return { response: { id: req.id, type: 'getText', text: '' } };
            }
            const ptr = mod._doc_get_text_ptr(handle);
            const text = ptr === 0 ? '' : textDecoder.decode(mod.HEAPU8.slice(ptr, ptr + len));
            return { response: { id: req.id, type: 'getText', text } };
        }
        case 'getStats': {
            const { mod, handle } = requireDoc();
            const ptr = mod._doc_alloc(6 * 4);
            if (ptr === 0) {
                throw new Error('WASM allocation failed');
            }
            try {
                mod._doc_get_stats(handle, ptr);
                const base = ptr >>> 2;
                const u32 = mod.HEAPU32;
                const stats: DocStats = {
                    activeChars: u32[base],
                    tombstoneChars: u32[base + 1],
                    blockCount: u32[base + 2],
                    pendingOps: u32[base + 3],
                    rawBytes: u32[base + 4],
                    compressedBytes: u32[base + 5],
                };
                return { response: { id: req.id, type: 'getStats', stats } };
            } finally {
                mod._doc_free(ptr);
            }
        }
        case 'destroy': {
            if (wasmModule !== null && docHandle !== 0) {
                wasmModule._doc_destroy(docHandle);
                docHandle = 0;
            }
            return { response: { id: req.id, type: 'destroy', ok: true } };
        }
    }
}

self.onmessage = async (event: MessageEvent<WorkerRequest>) => {
    const req = event.data;
    try {
        const { response, transfer } = await handleRequest(req);
        if (transfer && transfer.length > 0) {
            self.postMessage(response, transfer);
        } else {
            self.postMessage(response);
        }
    } catch (err) {
        const message = err instanceof Error ? err.message : String(err);
        self.postMessage({ id: req?.id, type: 'error', error: message } satisfies WorkerResponse);
    }
};
