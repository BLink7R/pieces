use pieces_core::{Document as CoreDocument, Error};
use std::{alloc, ptr, slice, str};

const OK: i32 = 0;
const INVALID_ARGUMENT: i32 = 1;
const INVALID_OFFSET: i32 = 2;
const BUFFER_TOO_SMALL: i32 = 3;
const INTERNAL_ERROR: i32 = 255;
const ERROR: usize = usize::MAX;

pub struct Document {
    value: CoreDocument,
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
    match CoreDocument::new() {
        Ok(value) => Box::into_raw(Box::new(Document { value })),
        Err(_) => ptr::null_mut(),
    }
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
    document
        .value
        .try_read()
        .and_then(|reader| reader.len())
        .unwrap_or(ERROR)
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_read(
    document: *const Document,
    buffer: *mut u8,
    capacity: usize,
) -> i32 {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return INVALID_ARGUMENT;
    };
    let text = match document.value.try_read().and_then(|reader| reader.text()) {
        Ok(text) => text,
        Err(error) => return error_status(error),
    };
    if capacity < text.len() {
        return BUFFER_TOO_SMALL;
    }
    if !text.is_empty() && buffer.is_null() {
        return INVALID_ARGUMENT;
    }
    if !text.is_empty() {
        unsafe { ptr::copy_nonoverlapping(text.as_ptr(), buffer, text.len()) };
    }
    OK
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_insert(
    document: *mut Document,
    offset: usize,
    text: *const u8,
    length: usize,
) -> i32 {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return INVALID_ARGUMENT;
    };
    if text.is_null() && length != 0 {
        return INVALID_ARGUMENT;
    }
    let text = if length == 0 {
        ""
    } else {
        match str::from_utf8(unsafe { slice::from_raw_parts(text, length) }) {
            Ok(text) => text,
            Err(_) => return INVALID_ARGUMENT,
        }
    };
    match document.value.try_write() {
        Ok(mut writer) => result_status(writer.insert(offset, text)),
        Err(error) => error_status(error),
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_delete(
    document: *mut Document,
    begin: usize,
    end: usize,
) -> i32 {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return INVALID_ARGUMENT;
    };
    match document.value.try_write() {
        Ok(mut writer) => result_status(writer.delete(begin, end)),
        Err(error) => error_status(error),
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_undo(document: *mut Document) -> i32 {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return INVALID_ARGUMENT;
    };
    match document.value.try_write() {
        Ok(mut writer) => result_status(writer.undo()),
        Err(error) => error_status(error),
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_redo(document: *mut Document) -> i32 {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return INVALID_ARGUMENT;
    };
    match document.value.try_write() {
        Ok(mut writer) => result_status(writer.redo()),
        Err(error) => error_status(error),
    }
}

#[unsafe(no_mangle)]
pub unsafe extern "C" fn pieces_wasm_document_sync_from(
    document: *mut Document,
    source: *const Document,
    cursor: usize,
) -> usize {
    let Some(document) = (unsafe { document.as_ref() }) else {
        return ERROR;
    };
    let Some(source) = (unsafe { source.as_ref() }) else {
        return ERROR;
    };
    document
        .value
        .try_sync_from(&source.value, cursor)
        .map(|result| result.cursor)
        .unwrap_or(ERROR)
}

fn result_status(result: pieces_core::Result<()>) -> i32 {
    result.map_or_else(error_status, |()| OK)
}

fn error_status(error: Error) -> i32 {
    match error {
        Error::InvalidArgument | Error::InvalidUtf8 => INVALID_ARGUMENT,
        Error::InvalidOffset | Error::InvalidTextBoundary => INVALID_OFFSET,
        Error::BufferTooSmall => BUFFER_TOO_SMALL,
        Error::Busy | Error::Native(_) => INTERNAL_ERROR,
    }
}
