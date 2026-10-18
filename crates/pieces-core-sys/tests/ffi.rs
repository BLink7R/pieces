use pieces_core_sys::*;
use std::ptr;

#[test]
fn edits_and_reads_a_document() {
    unsafe {
        let mut document = ptr::null_mut();
        assert_eq!(pieces_document_create(&mut document), PIECES_OK);
        assert!(!document.is_null());

        let inserted = "hello 世界".as_bytes();
        assert_eq!(
            pieces_document_insert(document, 0, inserted.as_ptr(), inserted.len()),
            PIECES_OK
        );

        let mut length = 0;
        assert_eq!(pieces_document_size(document, &mut length), PIECES_OK);
        assert_eq!(length, inserted.len());

        let mut output = vec![0; length];
        assert_eq!(
            pieces_document_read(document, output.as_mut_ptr(), output.len(), &mut length),
            PIECES_OK
        );
        assert_eq!(output, inserted);

        assert_eq!(pieces_document_delete(document, 0, 6), PIECES_OK);
        let mut remaining = 0;
        assert_eq!(pieces_document_size(document, &mut remaining), PIECES_OK);
        assert_eq!(remaining, "世界".len());

        pieces_document_destroy(document);
    }
}

#[test]
fn rejects_out_of_bounds_edits() {
    unsafe {
        let mut document = ptr::null_mut();
        assert_eq!(pieces_document_create(&mut document), PIECES_OK);

        let text = b"x";
        assert_eq!(
            pieces_document_insert(document, 1, text.as_ptr(), text.len()),
            PIECES_INVALID_OFFSET
        );
        assert_eq!(
            pieces_document_delete(document, 0, 1),
            PIECES_INVALID_OFFSET
        );

        pieces_document_destroy(document);
    }
}
