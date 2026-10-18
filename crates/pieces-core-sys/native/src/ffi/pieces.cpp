#include "pieces.h"

#include <cstring>
#include <new>
#include <string>

#include "text.hpp"

struct pieces_document
{
	PlainText<char> value;
};

extern "C" pieces_status pieces_document_create(pieces_document **out_document)
{
	if (out_document == nullptr)
		return PIECES_INVALID_ARGUMENT;

	*out_document = nullptr;
	try
	{
		*out_document = new pieces_document();
		return PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" void pieces_document_destroy(pieces_document *document)
{
	delete document;
}

extern "C" pieces_status pieces_document_size(const pieces_document *document, size_t *out_size)
{
	if (document == nullptr || out_size == nullptr)
		return PIECES_INVALID_ARGUMENT;

	try
	{
		*out_size = document->value.size();
		return PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" pieces_status pieces_document_read(
	const pieces_document *document,
	uint8_t *buffer,
	size_t capacity,
	size_t *out_length)
{
	if (document == nullptr || out_length == nullptr)
		return PIECES_INVALID_ARGUMENT;

	try
	{
		const std::string text = document->value.toString();
		*out_length = text.size();
		if (capacity < text.size())
			return PIECES_BUFFER_TOO_SMALL;
		if (!text.empty() && buffer == nullptr)
			return PIECES_INVALID_ARGUMENT;
		if (!text.empty())
			std::memcpy(buffer, text.data(), text.size());
		return PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" pieces_status pieces_document_insert(
	pieces_document *document,
	size_t byte_offset,
	const uint8_t *text,
	size_t text_length)
{
	if (document == nullptr || (text == nullptr && text_length != 0))
		return PIECES_INVALID_ARGUMENT;

	try
	{
		if (byte_offset > document->value.size())
			return PIECES_INVALID_OFFSET;
		if (text_length == 0)
			return PIECES_OK;

		const std::string value(reinterpret_cast<const char *>(text), text_length);
		return document->value.insert(byte_offset, value) == 0
			? PIECES_INTERNAL_ERROR
			: PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" pieces_status pieces_document_delete(
	pieces_document *document,
	size_t begin,
	size_t end)
{
	if (document == nullptr)
		return PIECES_INVALID_ARGUMENT;

	try
	{
		if (begin > end || end > document->value.size())
			return PIECES_INVALID_OFFSET;
		if (begin == end)
			return PIECES_OK;

		return document->value.del(begin, end) == 0
			? PIECES_INTERNAL_ERROR
			: PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" pieces_status pieces_document_undo(pieces_document *document)
{
	if (document == nullptr)
		return PIECES_INVALID_ARGUMENT;

	try
	{
		document->value.undo();
		return PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" pieces_status pieces_document_redo(pieces_document *document)
{
	if (document == nullptr)
		return PIECES_INVALID_ARGUMENT;

	try
	{
		document->value.redo();
		return PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}

extern "C" pieces_status pieces_document_sync_from(
	pieces_document *document,
	const pieces_document *source,
	size_t cursor,
	size_t *out_cursor,
	size_t *out_applied_operations)
{
	if (document == nullptr || source == nullptr || out_cursor == nullptr || out_applied_operations == nullptr)
		return PIECES_INVALID_ARGUMENT;

	try
	{
		if (cursor > document->value.size())
			return PIECES_INVALID_OFFSET;

		const Anchor anchor = document->value.toAnchor(cursor);
		auto operations = source->value.diff(document->value.frontline());
		*out_applied_operations = operations.size();
		document->value.apply(operations);

		const size_t updated_cursor = document->value.toOffset(anchor);
		if (updated_cursor == PlainText<char>::String::npos)
			return PIECES_INTERNAL_ERROR;
		*out_cursor = updated_cursor;
		return PIECES_OK;
	}
	catch (...)
	{
		return PIECES_INTERNAL_ERROR;
	}
}
