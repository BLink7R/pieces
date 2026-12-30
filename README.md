# Pieces

**Pieces** is a novel data structure implementation designed to address a specific challenge in Conflict-free Replicated Data Types (CRDTs) for text editing: supporting undo/redo operations for range formatting.

Current CRDT implementations for text editing often share a common shortcoming, they do not support undo/redo well. For example, [Peritext](https://www.inkandswitch.com/peritext/) and [colla](https://github.com/nomad/cola) do not support undo/redo; [Loro]() and [Yjs]() only support undo/redo when there is no incoming operations from other peers; [zed](https://zed.dev/blog/crdts) only supports undo/redo for plain text. Specifically, handling overlapping range operations and their history in a distributed environment is complex.

`Pieces` introduces a new approach to handle these operations efficiently:

- **Tag-based Range Operations**: Range operations are stored using left and right tags.
- **History Tracking**: Each tag records its belonging operation and references the newest operation that is older than it.
- **Performance**: The complexity of range formatting, as well as undo/redo operations, is linear.

The project is in an early state. A CodeMirror demo is available in `examples/pieces-codemirror`.

See [format values and API migration](format-values.md) for integer style keys, document-level value types, clearing styles, and synchronization.

The [product architecture and roadmap](product-plan.md) (in Chinese) describes the proposed C++ core, cross-language SDKs, persistence, and synchronization protocol.

The [RangeTree formatting design](rangetree-formats.md) (in Chinese) explains how to cache the winning operation at each endpoint instead of storing styles on every piece.

## C++ edit notifications

`PlainText` and `RichText` each support two synchronous listeners. Register them
between edits. Passing `{}` clears a listener. Each registration replaces the
previous callback for that event.

```cpp
PlainText<> doc;
PlainText<> peer(doc.origin());
std::string mirror;

doc.onChange([&](const ViewPatch &patch) {
    auto finalText = doc.toString();
    for (auto it = patch.splices.rbegin(); it != patch.splices.rend(); ++it)
        mirror.replace(it->offset, it->removed, finalText, it->newOffset, it->inserted);
    // Rich text renderers also reread patch.styles in the final document.
});
doc.onLocalChange([&](const auto &ops) { peer.apply(ops); });

doc.beginGroup();
doc.insert(0, "Hello");
doc.insert(5, "!");
doc.endGroup(); // one view patch and one local batch
```

- `onChange` receives nonempty view patches for local and remote edits, including
  undo and redo. Splice offsets refer to the old view. Read inserted content
  and its styles at `newOffset` in the final view. Style ranges are half-open
  final-view invalidations by key. Winner changes can invalidate equal values.
  All coordinates count visible `CharT` units. Objects each occupy one unit.
- `onLocalChange` receives accepted local operations in execution order, including
  operations with no visible effect. Remote `apply` never echoes operations.
- The outermost group, a grouped undo or redo, and a vector `apply` each emit
  at most one callback per event. Arguments live for the callback duration.
  Read the document there and defer further edits to the same document until
  both callbacks return. Callbacks should not throw.
- Core CRDT methods accept an optional `ViewPatch *` for callers that need to
  collect changes directly. Reuse the same patch for consecutive edits in
  a batch and start the next batch with an empty patch.
