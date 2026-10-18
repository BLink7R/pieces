//! Raw bindings to the native Pieces CRDT library.
//!
//! The API mirrors `native/include/pieces.h`. Callers own every document
//! returned by [`pieces_document_create`] and must release it with
//! [`pieces_document_destroy`].

use std::ffi::c_int;

pub const PIECES_OK: c_int = 0;
pub const PIECES_INVALID_ARGUMENT: c_int = 1;
pub const PIECES_INVALID_OFFSET: c_int = 2;
pub const PIECES_BUFFER_TOO_SMALL: c_int = 3;
pub const PIECES_INTERNAL_ERROR: c_int = 255;

#[repr(C)]
pub struct PiecesDocument {
    _private: [u8; 0],
}

unsafe extern "C" {
    pub fn pieces_document_create(out_document: *mut *mut PiecesDocument) -> c_int;
    pub fn pieces_document_destroy(document: *mut PiecesDocument);
    pub fn pieces_document_size(document: *const PiecesDocument, out_size: *mut usize) -> c_int;
    pub fn pieces_document_read(
        document: *const PiecesDocument,
        buffer: *mut u8,
        capacity: usize,
        out_length: *mut usize,
    ) -> c_int;
    pub fn pieces_document_insert(
        document: *mut PiecesDocument,
        byte_offset: usize,
        text: *const u8,
        text_length: usize,
    ) -> c_int;
    pub fn pieces_document_delete(document: *mut PiecesDocument, begin: usize, end: usize)
    -> c_int;
    pub fn pieces_document_undo(document: *mut PiecesDocument) -> c_int;
    pub fn pieces_document_redo(document: *mut PiecesDocument) -> c_int;
    pub fn pieces_document_sync_from(
        document: *mut PiecesDocument,
        source: *const PiecesDocument,
        cursor: usize,
        out_cursor: *mut usize,
        out_applied_operations: *mut usize,
    ) -> c_int;
}
