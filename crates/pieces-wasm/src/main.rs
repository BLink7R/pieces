use pieces_core_sys as ffi;
use std::{alloc, ptr};

const ERROR: usize = usize::MAX;

pub struct Document {
    raw: *mut ffi::PiecesDocument,
}

impl Drop for Document {
    fn drop(&mut self) {
        unsafe { ffi::pieces_document_destroy(self.raw) };
    }
}

fn main() {}

#[unsafe(no_mangle)]
pub extern "C" fn pieces_wasm_alloc(length: usize) -> *mut u8 {
    if length == 0 {
        return ptr::null_mut();
    }
    let layout = alloc::Layout::array::<u8>(length).expect("WASM allocation is too large");
    unsafe { alloc::alloc(layout) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_dealloc(pointer: *mut u8, capacity: usize) {
    if !pointer.is_null() && capacity != 0 {
        let layout = alloc::Layout::array::<u8>(capacity).expect("WASM allocation is too large");
        unsafe { alloc::dealloc(pointer, layout) };
    }
}

#[unsafe(no_mangle)]
pub extern "C" fn pieces_wasm_document_new() -> *mut Document {
    let mut raw = ptr::null_mut();
    if unsafe { ffi::pieces_document_create(&mut raw) } != ffi::PIECES_OK {
        return ptr::null_mut();
    }
    Box::into_raw(Box::new(Document { raw }))
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_free(document: *mut Document) {
    if !document.is_null() {
        drop(unsafe { Box::from_raw(document) });
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_size(document: *const Document) -> usize {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return ERROR;
    };
    let mut size = 0;
    if unsafe { ffi::pieces_document_size(document.raw, &mut size) } == ffi::PIECES_OK {
        size
    } else {
        ERROR
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_read(
    document: *const Document,
    buffer: *mut u8,
    capacity: usize,
) -> i32 {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return ffi::PIECES_INVALID_ARGUMENT;
    };
    let mut length = 0;
    unsafe { ffi::pieces_document_read(document.raw, buffer, capacity, &mut length) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_insert(
    document: *mut Document,
    offset: usize,
    text: *const u8,
    length: usize,
) -> i32 {
    let Some(document) = (unsafe { document.as_mut() }) else {
        return ffi::PIECES_INVALID_ARGUMENT;
    };
    unsafe { ffi::pieces_document_insert(document.raw, offset, text, length) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_delete(
    document: *mut Document,
    begin: usize,
    end: usize,
) -> i32 {
    let Some(document) = (unsafe { document.as_mut() }) else {
        return ffi::PIECES_INVALID_ARGUMENT;
    };
    unsafe { ffi::pieces_document_delete(document.raw, begin, end) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_undo(document: *mut Document) -> i32 {
    let Some(document) = (unsafe { document.as_mut() }) else {
        return ffi::PIECES_INVALID_ARGUMENT;
    };
    unsafe { ffi::pieces_document_undo(document.raw) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_redo(document: *mut Document) -> i32 {
    let Some(document) = (unsafe { document.as_mut() }) else {
        return ffi::PIECES_INVALID_ARGUMENT;
    };
    unsafe { ffi::pieces_document_redo(document.raw) }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_sync_from(
    document: *mut Document,
    source: *mut Document,
    cursor: usize,
) -> usize {
    let Some(document) = (unsafe { document.as_mut() }) else {
        return ERROR;
    };
    let Some(source) = (unsafe { source.as_mut() }) else {
        return ERROR;
    };
    let mut updated_cursor = 0;
    let mut applied = 0;
    let status = unsafe {
        ffi::pieces_document_sync_from(
            document.raw,
            source.raw,
            cursor,
            &mut updated_cursor,
            &mut applied,
        )
    };
    if status == ffi::PIECES_OK {
        updated_cursor
    } else {
        ERROR
    }
}
