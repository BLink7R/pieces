# Pieces 分层与维护原则

优先维护基础存储层和 CRDT 层的正确性、性能与接口边界。当前面向编辑器的接口为 Demo 设计，后续可能大幅调整。不要让 Demo 的交互方式或撤销栈策略约束底层算法。

## 坐标与命名规则

- `offset` 和 `size` 分别表示以模板参数 `CharT` 为单位的偏移和长度。当前内部统一使用这套坐标，包括历史坐标和可见坐标。
- `pos` 和 `length` 分别表示按字符计数的偏移和长度。在 UTF-8 等变长编码中，一个字符可能占用多个 `CharT` 单位。

WASM 目标使用 `char16_t`，按 UTF-16 码元计数，与浏览器中 JavaScript 字符串的索引和长度一致。其他目标通常使用 `char`，存储 UTF-8 文本时按字节计数。

渲染层负责将字符坐标（`pos`、`length`）转换为内部使用的 `CharT` 单位坐标（`offset`、`size`）。

## 基础存储层

`PieceTree` 和 `RangeTree` 使用 `StoredOperation`、`StoredAnchor`、`RangeTag` 等内部类型。调用方负责传入有效的内部数据。树维护自身结构和索引的不变量，可以用断言检查前置条件，无需重复校验外部操作及其投递顺序。

- `PieceTree` 维护内容顺序、分片、历史长度和可见长度。内部锚点的坐标换算统一放在这里，使用 `historyOffset` 和 `visibleOffset`。
- `RangeTree` 维护区间端点的存储、排序、查询和天际线。删除和格式通过各自的树调用共用的 `seedOld`、`redoRangeOp` 和 `undoRangeOp`。撤销返回的被覆盖操作已修复 `old`，调用方按返回顺序重新激活，无需再次调用 `seedOld`。

### 区间端点

- 端点按历史偏移升序排列。同一位置先排右端点（操作从旧到新），再排左端点（操作从新到旧）。
- `Active` 端点的 `old` 指向早于当前操作且跨越该端点的最新生效操作，若无则为 `nullptr`。共用同侧锚点的操作不互为该侧的 `old`。

## CRDT 层

`TextCRDT` 和 `RichTextCRDT` 都可以作为对外文档类型的基类。`TextCRDT` 只处理纯文本操作和共享的历史、区间算法。`RichTextCRDT` 在此基础上扩展格式、段落头和内联对象，其他操作交回基类。保持单条 `apply`、历史状态切换和操作导出的通用分发入口，具体格式处理函数留在派生类中。批量应用和通过基类引用调用时也应保留派生类行为。

`TextCRDT` 和 `RichTextCRDT` 封装两棵树，对外接收可传输的 `Operation` 和 `Anchor`。这一层负责校验操作类型、锚点、范围、依赖及操作进入顺序，处理重复操作，并将有效输入转换为内部存储类型后协调两棵树的更新。

例如，`TextCRDT::offset` 负责解析和校验外部锚点，再调用 `PieceTree::visibleOffset`。已有 `StoredAnchor` 的内部路径直接调用树方法，避免来回转换。

区间操作共用 `RangeTree::apply`，它只读访问 `PieceTree`。创建删除端点时，`TextCRDT` 先用 `PieceTree::splitAt` 对齐边界，以便按整个 Piece 更新 `tombStone` 和可见长度。格式操作直接使用历史偏移，由 `RichTextCRDT` 刷新端点的 `winner`。设置、清除、撤销和重做格式都不切分 Piece。

## 编辑器接口层

`PlainText` 和 `RichText` 面向第三方开发者。设计公开编辑 API 时，优先提供按位置、内容和样式表达的本地操作，由这一层构造 CRDT 操作。远端变更统一通过同步接口合并，避免要求调用方手工构造 CRDT 操作。

本地撤销和重做栈、编辑分组、对外通知属于这一层。底层可以在更新过程中收集视图变化，由编辑器接口在整次操作或批次完成后统一通知。远端合并不进入本地撤销栈，也不作为本地操作再次发出。
