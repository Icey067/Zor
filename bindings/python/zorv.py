import ctypes
import os
from pathlib import Path
from typing import Optional


def _default_lib_path() -> Path:
    env_path = os.environ.get("ZORV_LIB_PATH")
    if env_path:
        return Path(env_path)
    return Path(__file__).resolve().parent.parent / "lib" / "libzorv.so"


class ZorvLib:
    def __init__(self, lib_path: Optional[Path] = None) -> None:
        path = lib_path or _default_lib_path()
        self._lib = ctypes.CDLL(str(path))

        self._lib.doc_create.argtypes = [ctypes.c_uint64]
        self._lib.doc_create.restype = ctypes.c_uint32

        self._lib.doc_destroy.argtypes = [ctypes.c_uint32]
        self._lib.doc_destroy.restype = None

        self._lib.doc_local_insert.argtypes = [ctypes.c_uint32, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
        self._lib.doc_local_insert.restype = ctypes.c_size_t

        self._lib.doc_local_delete.argtypes = [ctypes.c_uint32, ctypes.c_size_t, ctypes.c_size_t]
        self._lib.doc_local_delete.restype = ctypes.c_size_t

        self._lib.doc_get_state_vector.argtypes = [ctypes.c_uint32]
        self._lib.doc_get_state_vector.restype = ctypes.c_size_t

        self._lib.doc_encode_delta.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.c_size_t]
        self._lib.doc_encode_delta.restype = ctypes.c_size_t

        self._lib.doc_apply_delta.argtypes = [ctypes.c_uint32, ctypes.c_void_p, ctypes.c_size_t]
        self._lib.doc_apply_delta.restype = ctypes.c_uint32

        self._lib.doc_get_out_ptr.argtypes = [ctypes.c_uint32]
        self._lib.doc_get_out_ptr.restype = ctypes.c_void_p

        self._lib.doc_get_text.argtypes = [ctypes.c_uint32]
        self._lib.doc_get_text.restype = ctypes.c_size_t

        self._lib.doc_get_text_ptr.argtypes = [ctypes.c_uint32]
        self._lib.doc_get_text_ptr.restype = ctypes.c_void_p

        self._lib.doc_undo.argtypes = [ctypes.c_uint32]
        self._lib.doc_undo.restype = ctypes.c_size_t

        self._lib.doc_redo.argtypes = [ctypes.c_uint32]
        self._lib.doc_redo.restype = ctypes.c_size_t


_shared_lib: Optional[ZorvLib] = None


def _get_lib() -> ZorvLib:
    global _shared_lib
    if _shared_lib is None:
        _shared_lib = ZorvLib()
    return _shared_lib


class ZorvDoc:
    def __init__(self, client_id: int = 1) -> None:
        self._lib = _get_lib()._lib
        self._handle = self._lib.doc_create(client_id)
        if self._handle == 0:
            raise RuntimeError("Failed to create ZorvDoc")

    def _read_out(self, length: int) -> bytes:
        if length == 0:
            return b""
        ptr = self._lib.doc_get_out_ptr(self._handle)
        if not ptr:
            return b""
        return ctypes.string_at(ptr, length)

    def insert(self, index: int, text: str) -> bytes:
        raw = text.encode("utf-8")
        if not raw:
            return b""
        n = self._lib.doc_local_insert(self._handle, index, raw, len(raw))
        return self._read_out(n)

    def delete(self, index: int, length: int) -> bytes:
        if length <= 0:
            return b""
        n = self._lib.doc_local_delete(self._handle, index, length)
        return self._read_out(n)

    def get_text(self) -> str:
        n = self._lib.doc_get_text(self._handle)
        if n == 0:
            return ""
        ptr = self._lib.doc_get_text_ptr(self._handle)
        if not ptr:
            return ""
        return ctypes.string_at(ptr, n).decode("utf-8")

    def get_state_vector(self) -> bytes:
        n = self._lib.doc_get_state_vector(self._handle)
        return self._read_out(n)

    def encode_delta(self, remote_sv: bytes = b"") -> bytes:
        if not remote_sv:
            n = self._lib.doc_encode_delta(self._handle, None, 0)
            return self._read_out(n)
        buf = ctypes.create_string_buffer(remote_sv, len(remote_sv))
        n = self._lib.doc_encode_delta(self._handle, ctypes.cast(buf, ctypes.c_void_p), len(remote_sv))
        return self._read_out(n)

    def apply_delta(self, delta: bytes) -> int:
        if not delta:
            return 0
        buf = ctypes.create_string_buffer(delta, len(delta))
        return int(self._lib.doc_apply_delta(self._handle, ctypes.cast(buf, ctypes.c_void_p), len(delta)))

    def undo(self) -> bytes:
        n = self._lib.doc_undo(self._handle)
        return self._read_out(n)

    def redo(self) -> bytes:
        n = self._lib.doc_redo(self._handle)
        return self._read_out(n)

    def close(self) -> None:
        if self._handle != 0:
            self._lib.doc_destroy(self._handle)
            self._handle = 0

    def __del__(self) -> None:
        self.close()
