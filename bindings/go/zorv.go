package zorv

/*
#cgo LDFLAGS: -L${SRCDIR}/../lib -lzorv -Wl,-rpath,${SRCDIR}/../lib
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

uint32_t doc_create(uint64_t client_id);
void doc_destroy(uint32_t handle);
size_t doc_local_insert(uint32_t handle, size_t index, const char* utf8, size_t len);
size_t doc_local_delete(uint32_t handle, size_t index, size_t len);
size_t doc_get_state_vector(uint32_t handle);
size_t doc_encode_delta(uint32_t handle, const uint8_t* remote_sv, size_t sv_len);
uint32_t doc_apply_delta(uint32_t handle, const uint8_t* data, size_t len);
const uint8_t* doc_get_out_ptr(uint32_t handle);
size_t doc_get_text(uint32_t handle);
const char* doc_get_text_ptr(uint32_t handle);
size_t doc_undo(uint32_t handle);
size_t doc_redo(uint32_t handle);
*/
import "C"
import "unsafe"

type Doc struct {
	handle C.uint32_t
}

func NewDoc(clientID uint64) *Doc {
	return &Doc{handle: C.doc_create(C.uint64_t(clientID))}
}

func (d *Doc) Close() {
	if d.handle != 0 {
		C.doc_destroy(d.handle)
		d.handle = 0
	}
}

func (d *Doc) readOut(n C.size_t) []byte {
	if n == 0 {
		return nil
	}
	ptr := C.doc_get_out_ptr(d.handle)
	if ptr == nil {
		return nil
	}
	return C.GoBytes(unsafe.Pointer(ptr), C.int(n))
}

func (d *Doc) Insert(index int, text string) []byte {
	if len(text) == 0 {
		return nil
	}
	cstr := C.CString(text)
	defer C.free(unsafe.Pointer(cstr))
	n := C.doc_local_insert(d.handle, C.size_t(index), cstr, C.size_t(len(text)))
	return d.readOut(n)
}

func (d *Doc) Delete(index int, length int) []byte {
	if length <= 0 {
		return nil
	}
	n := C.doc_local_delete(d.handle, C.size_t(index), C.size_t(length))
	return d.readOut(n)
}

func (d *Doc) Text() string {
	n := C.doc_get_text(d.handle)
	if n == 0 {
		return ""
	}
	ptr := C.doc_get_text_ptr(d.handle)
	if ptr == nil {
		return ""
	}
	return C.GoStringN(ptr, C.int(n))
}

func (d *Doc) StateVector() []byte {
	n := C.doc_get_state_vector(d.handle)
	return d.readOut(n)
}

func (d *Doc) EncodeDelta(remoteSV []byte) []byte {
	if len(remoteSV) == 0 {
		n := C.doc_encode_delta(d.handle, nil, 0)
		return d.readOut(n)
	}
	n := C.doc_encode_delta(d.handle, (*C.uint8_t)(unsafe.Pointer(&remoteSV[0])), C.size_t(len(remoteSV)))
	return d.readOut(n)
}

func (d *Doc) ApplyDelta(delta []byte) uint32 {
	if len(delta) == 0 {
		return 0
	}
	return uint32(C.doc_apply_delta(d.handle, (*C.uint8_t)(unsafe.Pointer(&delta[0])), C.size_t(len(delta))))
}

func (d *Doc) Undo() []byte {
	n := C.doc_undo(d.handle)
	return d.readOut(n)
}

func (d *Doc) Redo() []byte {
	n := C.doc_redo(d.handle)
	return d.readOut(n)
}
