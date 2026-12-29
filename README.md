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
