//! Safe Rust access to the native Pieces plain-text CRDT.
//!
//! A [`Document`] can be cloned and shared. Multiple readers may hold the
//! document concurrently, while writers have exclusive access. Lock
//! acquisition is asynchronous and uses Tokio's fair, write-preferring
//! [`RwLock`](tokio::sync::RwLock).

use pieces_core_sys as ffi;
use std::{error, fmt, ptr::NonNull, sync::Arc};
use tokio::sync::{RwLock, RwLockReadGuard, RwLockWriteGuard};

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Error {
    InvalidArgument,
    InvalidOffset,
    InvalidTextBoundary,
    BufferTooSmall,
    InvalidUtf8,
    Busy,
    Native(i32),
}

impl fmt::Display for Error {
    fn fmt(&self, formatter: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::InvalidArgument => formatter.write_str("invalid argument"),
            Self::InvalidOffset => formatter.write_str("text byte offset is out of bounds"),
            Self::InvalidTextBoundary => {
                formatter.write_str("text byte offset is not a UTF-8 character boundary")
            }
            Self::BufferTooSmall => formatter.write_str("output buffer is too small"),
            Self::InvalidUtf8 => formatter.write_str("document contains invalid UTF-8"),
            Self::Busy => formatter.write_str("document is already locked"),
            Self::Native(status) => write!(formatter, "native Pieces error {status}"),
        }
    }
}

impl error::Error for Error {}

pub type Result<T> = std::result::Result<T, Error>;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct SyncResult {
    pub cursor: usize,
    pub applied_operations: usize,
}

#[derive(Clone)]
pub struct Document {
    inner: Arc<RwLock<NativeDocument>>,
}

pub struct DocumentReadGuard<'a> {
    inner: RwLockReadGuard<'a, NativeDocument>,
}

pub struct DocumentWriteGuard<'a> {
    inner: RwLockWriteGuard<'a, NativeDocument>,
}

struct NativeDocument {
    raw: NonNull<ffi::PiecesDocument>,
}

// The native object has no thread affinity. All access is mediated by the
// RwLock: shared guards only call const C++ operations and mutations require
// an exclusive guard.
unsafe impl Send for NativeDocument {}
unsafe impl Sync for NativeDocument {}

impl Document {
    pub fn new() -> Result<Self> {
        let mut raw = std::ptr::null_mut();
        status(unsafe { ffi::pieces_document_create(&mut raw) })?;
        let raw = NonNull::new(raw).ok_or(Error::Native(ffi::PIECES_INTERNAL_ERROR))?;
        Ok(Self {
            inner: Arc::new(RwLock::new(NativeDocument { raw })),
        })
    }

    pub async fn read(&self) -> DocumentReadGuard<'_> {
        DocumentReadGuard {
            inner: self.inner.read().await,
        }
    }

    pub async fn write(&self) -> DocumentWriteGuard<'_> {
        DocumentWriteGuard {
            inner: self.inner.write().await,
        }
    }

    pub fn try_read(&self) -> Result<DocumentReadGuard<'_>> {
        self.inner
            .try_read()
            .map(|inner| DocumentReadGuard { inner })
            .map_err(|_| Error::Busy)
    }

    pub fn try_write(&self) -> Result<DocumentWriteGuard<'_>> {
        self.inner
            .try_write()
            .map(|inner| DocumentWriteGuard { inner })
            .map_err(|_| Error::Busy)
    }

    /// Pulls missing operations from `source` while preserving `cursor`.
    ///
    /// Do not call this while holding a read or write guard for either
    /// document. Locks for distinct documents are acquired in address order,
    /// so reciprocal synchronization cannot deadlock.
    pub async fn sync_from(&self, source: &Self, cursor: usize) -> Result<SyncResult> {
        if Arc::ptr_eq(&self.inner, &source.inner) {
            let document = self.inner.read().await;
            return unchanged_sync(&document, cursor);
        }

        if Arc::as_ptr(&self.inner) < Arc::as_ptr(&source.inner) {
            let mut document = self.inner.write().await;
            let source = source.inner.read().await;
            sync_native(&mut document, &source.raw, cursor)
        } else {
            let source = source.inner.read().await;
            let mut document = self.inner.write().await;
            sync_native(&mut document, &source.raw, cursor)
        }
    }

    pub fn try_sync_from(&self, source: &Self, cursor: usize) -> Result<SyncResult> {
        if Arc::ptr_eq(&self.inner, &source.inner) {
            let document = self.inner.try_read().map_err(|_| Error::Busy)?;
            return unchanged_sync(&document, cursor);
        }

        if Arc::as_ptr(&self.inner) < Arc::as_ptr(&source.inner) {
            let mut document = self.inner.try_write().map_err(|_| Error::Busy)?;
            let source = source.inner.try_read().map_err(|_| Error::Busy)?;
            sync_native(&mut document, &source.raw, cursor)
        } else {
            let source = source.inner.try_read().map_err(|_| Error::Busy)?;
            let mut document = self.inner.try_write().map_err(|_| Error::Busy)?;
            sync_native(&mut document, &source.raw, cursor)
        }
    }
}

impl DocumentReadGuard<'_> {
    /// Returns the UTF-8 byte length of the document.
    pub fn len(&self) -> Result<usize> {
        self.inner.len()
    }

    pub fn is_empty(&self) -> Result<bool> {
        self.len().map(|length| length == 0)
    }

    pub fn text(&self) -> Result<String> {
        self.inner.text()
    }
}

impl DocumentWriteGuard<'_> {
    /// Returns the UTF-8 byte length of the document.
    pub fn len(&self) -> Result<usize> {
        self.inner.len()
    }

    pub fn is_empty(&self) -> Result<bool> {
        self.len().map(|length| length == 0)
    }

    pub fn text(&self) -> Result<String> {
        self.inner.text()
    }

    /// Inserts UTF-8 text at a byte offset that is a character boundary.
    pub fn insert(&mut self, byte_offset: usize, text: &str) -> Result<()> {
        let current = self.inner.text()?;
        if byte_offset > current.len() {
            return Err(Error::InvalidOffset);
        }
        if !current.is_char_boundary(byte_offset) {
            return Err(Error::InvalidTextBoundary);
        }
        status(unsafe {
            ffi::pieces_document_insert(
                self.inner.raw.as_ptr(),
                byte_offset,
                text.as_ptr(),
                text.len(),
            )
        })
    }

    /// Deletes a byte range whose endpoints are UTF-8 character boundaries.
    pub fn delete(&mut self, begin: usize, end: usize) -> Result<()> {
        let current = self.inner.text()?;
        if begin > end || end > current.len() {
            return Err(Error::InvalidOffset);
        }
        if !current.is_char_boundary(begin) || !current.is_char_boundary(end) {
            return Err(Error::InvalidTextBoundary);
        }
        status(unsafe { ffi::pieces_document_delete(self.inner.raw.as_ptr(), begin, end) })
    }

    pub fn undo(&mut self) -> Result<()> {
        status(unsafe { ffi::pieces_document_undo(self.inner.raw.as_ptr()) })
    }

    pub fn redo(&mut self) -> Result<()> {
        status(unsafe { ffi::pieces_document_redo(self.inner.raw.as_ptr()) })
    }
}

impl NativeDocument {
    fn len(&self) -> Result<usize> {
        let mut length = 0;
        status(unsafe { ffi::pieces_document_size(self.raw.as_ptr(), &mut length) })?;
        Ok(length)
    }

    fn text(&self) -> Result<String> {
        let length = self.len()?;
        let mut bytes = vec![0; length];
        let mut written = 0;
        status(unsafe {
            ffi::pieces_document_read(
                self.raw.as_ptr(),
                bytes.as_mut_ptr(),
                bytes.len(),
                &mut written,
            )
        })?;
        bytes.truncate(written);
        String::from_utf8(bytes).map_err(|_| Error::InvalidUtf8)
    }
}

impl Drop for NativeDocument {
    fn drop(&mut self) {
        unsafe { ffi::pieces_document_destroy(self.raw.as_ptr()) };
    }
}

fn sync_native(
    document: &mut NativeDocument,
    source: &NonNull<ffi::PiecesDocument>,
    cursor: usize,
) -> Result<SyncResult> {
    let mut updated_cursor = 0;
    let mut applied_operations = 0;
    status(unsafe {
        ffi::pieces_document_sync_from(
            document.raw.as_ptr(),
            source.as_ptr(),
            cursor,
            &mut updated_cursor,
            &mut applied_operations,
        )
    })?;
    Ok(SyncResult {
        cursor: updated_cursor,
        applied_operations,
    })
}

fn unchanged_sync(document: &NativeDocument, cursor: usize) -> Result<SyncResult> {
    if cursor > document.len()? {
        return Err(Error::InvalidOffset);
    }
    Ok(SyncResult {
        cursor,
        applied_operations: 0,
    })
}

fn status(value: i32) -> Result<()> {
    match value {
        ffi::PIECES_OK => Ok(()),
        ffi::PIECES_INVALID_ARGUMENT => Err(Error::InvalidArgument),
        ffi::PIECES_INVALID_OFFSET => Err(Error::InvalidOffset),
        ffi::PIECES_BUFFER_TOO_SMALL => Err(Error::BufferTooSmall),
        other => Err(Error::Native(other)),
    }
}
