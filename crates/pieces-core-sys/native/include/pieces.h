#ifndef PIECES_H
#define PIECES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pieces_document pieces_document;

typedef enum pieces_status {
    PIECES_OK = 0,
    PIECES_INVALID_ARGUMENT = 1,
    PIECES_INVALID_OFFSET = 2,
    PIECES_BUFFER_TOO_SMALL = 3,
    PIECES_INTERNAL_ERROR = 255
} pieces_status;

pieces_status pieces_document_create(pieces_document **out_document);
void pieces_document_destroy(pieces_document *document);

pieces_status pieces_document_size(
    const pieces_document *document,
    size_t *out_size);

pieces_status pieces_document_read(
    const pieces_document *document,
    uint8_t *buffer,
    size_t capacity,
    size_t *out_length);

pieces_status pieces_document_insert(
    pieces_document *document,
    size_t byte_offset,
    const uint8_t *text,
    size_t text_length);

pieces_status pieces_document_delete(
    pieces_document *document,
    size_t begin,
    size_t end);

pieces_status pieces_document_undo(pieces_document *document);
pieces_status pieces_document_redo(pieces_document *document);

pieces_status pieces_document_sync_from(
    pieces_document *document,
    const pieces_document *source,
    size_t cursor,
    size_t *out_cursor,
    size_t *out_applied_operations);

#ifdef __cplusplus
}
#endif

#endif
