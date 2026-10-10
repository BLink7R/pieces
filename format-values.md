# Format values and API migration

## Core model

`RichText<Value, CharT = char>` and `RichTextCRDT<Value, CharT = char>` use one
value type for the entire document. `StyleKey` is an `int`; keys need not be
contiguous or registered, and negative keys are valid. The document lazily owns
one range tree per key. There is no `FormatProvider`.

`Value` must be copy constructible and have snapshot semantics. It need not be
default constructible, comparable, hashable, or serializable. Use an immutable
value or an owning value type; copies of mutable shared objects would allow
external changes to rewrite the meaning of historical operations.

For heterogeneous styles, use `std::variant`:

```cpp
using Value = std::variant<bool, int64_t, double, std::string>;
RichText<Value> doc;
doc.insert(0, "hello");
doc.format(1, 0, 5, Value(true));
doc.format(2, 0, 5, Value(std::string("serif")));
auto family = doc.explicitStyle(2, 1); // optional<Value>, an owning snapshot

doc.clearStyle(2, 0, 5);
assert(!doc.explicitStyle(2, 1));
doc.undo(); // restores serif
```

A single-type document can simply use `RichText<int>` or `RichText<MyValue>`.
The API returns operation stamps, as before; zero indicates a rejected edit.
Offset ranges are half-open `[begin, end)` and must be nonempty and in bounds.
Styles always use `OpenedRange`, so text inserted at a boundary inherits the
styles on its left. `format<OpenedRange>` and `clearStyle<OpenedRange>` are
supported; `ClosedRange` is reserved for deletions. Anchor overloads accept
`FormatRange`, with implicit conversion from `OpenedRange` only. Both style
anchors must be reversed; invalid directions are rejected before storing the
operation, including during synchronization.

## Clear, absent, and default

A `Formatting<Value>` operation carries `std::optional<Value>`. An empty outer
optional is an explicit clear operation; it masks older formatting, participates
in synchronization, and can be undone/redone. It is not removal of history.
A null-like value inside `Value` is still an explicit value and is distinct from
clear. `explicitStyle(key, offset)` returns an owning optional snapshot; it is
empty for absent/cleared styles and out-of-bounds offsets. Defaults and
inheritance are resolved by the caller, not stored in the CRDT.

## Synchronization and adapters

`diff()` exports formats and clears, including integer keys, values and both
anchor directions. Operations are exported in Lamport order so prerequisites
precede dependent ranges and undo/redo. `apply()` rejects a format whose C++
`Value` type differs from the document type. This is not per-key schema checking:
the application must validate each key's allowed variant alternative before
applying external operations. The existing batch `apply()` API returns void;
use the single-operation boolean result when rejection must be reported.

Application wrappers own string/enum-to-int mapping, defaults, per-key type
validation, and serialization. Integer key meanings must agree across replicas,
or adapters must translate keys during exchange. Peers needing identical
rendering must also agree on defaults and inheritance rules.

`wasm/richtext.hpp` defines `WasmStyleValue` (bool, int64, double, string, bytes)
and `WasmRichText` (UTF-16). These are native, owned values without JS handles.
An FFI codec must define stable wire type tags, validate values, and copy them
into this representation; variant indices and C++ object layout are not a wire
protocol. The existing Embind module still exports plain text only; this change
does not add a rich-text JavaScript binding or a serialization format.

## Migrating callers

- `RichText<MyFormatProvider>` becomes `RichText<MyValue>`.
- Replace style registration and string keys with application-owned integer keys.
- `format<RangeType, T>(name, ...)` becomes `format<RangeType>(key, ..., Value(...))`.
- `Formatting<RangeType, T>` becomes `Formatting<Value>`; the range's anchor
  directions preserve its boundary semantics.
- `style<T>(name, offset)` becomes `explicitStyle(key, offset)`; the wrapper
  extracts a variant alternative and resolves a default when needed.
- Use `clearStyle` rather than writing a default value to represent inheritance.

`Operation` now has a virtual destructor so exported operations containing owned
values are destroyed correctly and format value types can be checked safely.
This changes its C++ layout; rebuild consumers, and do not transmit raw structs.
