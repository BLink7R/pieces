# Pieces 产品化方案：一个文档内核，多种宿主

设计草案 · 基线 `d7beefe` · 下文区分现有实现与规划，接口示例不是已发布的 API。

现有实现参考：[CRDT 与数据结构设计](design.md) · [富文本值类型和 API 约定](format-values.md) · [CodeMirror 示例](examples/pieces-codemirror/src/main.ts)

## 1. 产品目标与第一条交付路径

把 Pieces 定位为**可嵌入、离线优先、支持协同撤销的文档引擎**。首个可交付产品是一个能保存、恢复、断线编辑、重连合并的 Web 编辑器，以及可独立使用的 SDK。不是先做一套完整办公软件，也不是先做通用分布式存储。

第一条路径：现有 CodeMirror → TypeScript SDK → WebAssembly → C++ Core。浏览器用 IndexedDB，协作用 WebSocket，服务端初期可用 Node.js 复用同一 WASM 构建。并行保留原生 C ABI 的小型验证程序，不在第一版维护五种正式 SDK。第一个富文本验证场景是多人重叠设置样式、清除、插入和撤销；不等到完整富文本 UI 做完才验证数据模型。

### 现有代码怎么处理

| 仓库位置 | 保留 | 改造方向 |
|---|---|---|
| `src/gb+tree.hpp`、`piecetree.hpp`、`rangetree.hpp`、`storedop.hpp` | 索引、锚点、历史和内部内存结构 | 私有实现，不成为语言或存储协议 |
| `src/textcrdt.hpp`、`richtextcrdt.hpp` | 操作合并、依赖解析、格式与撤销语义 | 补批量结果、校验、增量变化输出、版本接口 |
| `src/text.hpp`、`text.cpp` | 同步编辑 API、撤销/重做及分组 | 收敛为一个公共 Document 门面；纯文本/富文本复用历史逻辑，保留原接口过渡 |
| `wasm/richtext.hpp` | 有所有权的样式值集合、UTF-16 文档实例 | 移为平台无关的产品类型；不引入 JS 句柄 |
| `wasm/wasm_bindings.cpp`、`pieces-wasm.d.ts` | 现有 Demo 兼容层 | 目前只导出 PlainText；逐步让 TS 适配新 ABI，避免手写第二套操作转换 |
| `examples/pieces-codemirror/src/main.ts` | 可运行的集成样例 | 拆为编辑器适配、会话、传输；去掉对其他编辑器实例和整篇刷新的依赖 |
| 根 `CMakeLists.txt` | CMake、vcpkg、现有测试 | 建立可独立链接的库目标，测试、原生库、WASM 复用同一份实现 |

## 2. 分层与依赖方向

```text
产品：编辑器 / 桌面应用 / 后台服务
  │ 业务命令、保存状态、在线用户、选区
  │
编辑器适配器（CodeMirror、富文本视图、原生控件）
  │ EditBatch ↓                       ↑ ViewPatch
  │
语言 SDK / DocumentSession ──────────── Storage、Transport、AssetStore、Auth
  │ 单文档串行调度、恢复、重试、事件          ↑ 宿主实现 IO
  │
平台绑定：TS/WASM 或 Swift、Kotlin、C#、Rust 等的 FFI
  │ 稳定 C ABI / 字节缓冲区
  │
C++ Core：Document 门面 + 纯计算的操作编解码 + CRDT + 索引
```

**分界原则：影响副本最后得到什么内容的规则，在 Core 内只实现一次。何时读取、发给谁、如何重试、如何展示，由宿主决定。** 不把文件路径、socket、HTTP 客户端、数据库或语言运行时对象传进 Core。没有网络、没有文件系统也要能完成编辑、合并、导出与恢复测试。

- Core 在内存中同步执行。同一文档允许多个副本并发编辑，但对每个本地实例的编辑、远端合并和差量生成要串行执行。宿主负责队列、Worker 或线程，不在 Core 内等待外部 IO。
- 会话负责打开/关闭、异步任务、保存与同步状态。默认提供内存会话；仅本地保存不需要网络，服务端无界面时也不需要编辑器。
- 撤销的语义转换和组内顺序留在 Core；何时合并连续输入、何时切组是编辑器策略。多人共享文档状态，不共享各自的 Ctrl+Z 栈。初版可明确关闭文档即清空会话撤销栈；若要求跨重启恢复，需额外保存私有历史、组边界与身份，不能从共享日志猜测。
- 账号、权限、文档目录、评论、协作邀请、版本订阅属于产品。用户 ID、文档 ID、写入副本 ID 是三个不同概念。

## 3. Core 要补的最小契约

### 3.1 不混用三类数据

| 名称 | 用途 | 例子 | 能否跨设备重放 |
|---|---|---|---|
| `EditBatch` | 用户在当前视图上的意图 | 替换 `[4,6)`、设置颜色 | 否，偏移依赖当前版本 |
| `ChangeBatch` | 已生成且不可变的历史操作 | 有 ID 的插入、锚点删除、格式、撤销 | 是，按依赖顺序应用 |
| `ViewPatch` | 一次合并对当前视图的影响 | splice、样式区间失效、对象变化 | 否，只用于对应的视图版本 |

建议 `edit(batch) → {changes, patch, version}`，`apply(changes) → {status, accepted, patch, version}`。`undo/redo` 走同样的输出路径。同步与存储使用同一份已接受的历史，不用 `toString()` 推断差量。没有可见变化时也可能有必须保存的操作，例如第二个并发删除和更新版本的重复撤销。接收远端操作不进入本地撤销栈。

V1 约定：一批替换命令按批前文档坐标表达，互不重叠，适配器或门面统一按位置降序执行。视图补丁带 `fromRevision/toRevision`，使用批前坐标及明确的顺序；过期时按范围或全量重新获取。视图 revision 是本地序号，不是同步版本向量。远程合并前保存选区两端的锚点和方向，合并后再解析；避免把远端补丁重新当作本地输入。IME 合成、多光标、粘贴和撤销组分别有集成测试。

### 3.2 对外能力

- 生命周期：`create/openFromCheckpoint/close`，独立的文档身份与写入者身份；明确容量限制和错误。
- 查询：`length/readRange/readRuns/anchorAt/resolveAnchor`。`readRuns` 按范围返回文本、样式与对象引用，避免逐字符跨 FFI 查询。当前 `slice()` 先拼整篇，需要改成按范围遍历。
- 编辑：插入、删除、替换、样式设置/清除、对象、分组撤销、指定撤销。普通 UI 只开放有权限的命令。
- 副本同步：`version/diff/applyBatch`；持久化：`exportCheckpoint/importCheckpoint`。首版 checkpoint 可为完整操作集的编码，不承诺比重放快。
- 校验：精确匹配 Replica ID、合法操作类型与值类型、锚点范围、文档归属、长度与资源上限、保留 ID、时钟溢出。任何外部字节不能依赖 `assert` 才能安全拒绝。

### 3.3 宿主语言的三个使用层次

| 接口 | 面向的调用者 | 由谁管理 IO |
|---|---|---|
| `DocumentCore` | 已有同步或存储系统的应用、无界面服务 | 调用者直接读写操作批和检查点 |
| `DocumentSession` | 需要接入自定义存储或传输的应用 | SDK 调度，调用者提供适配器 |
| `Document` + 编辑器适配器 | 希望直接集成协作编辑的应用 | SDK 使用配置好的平台实现 |

```ts
// TypeScript SDK 目标用法：移除 transport 后仍可离线编辑和保存。
const doc = await Document.open('document-123', {
  storage: new IndexedDBStorage(),
  transport: new WebSocketTransport('wss://example.com/sync')
})
doc.onChange(({ patch }) => editor.applyChanges(patch))
doc.transact(tx => {
  tx.insert(0, 'Hello Pieces')
  tx.format(0, 5, { bold: true })
})
await doc.flush()
```

示例中的 `transact` 按调用顺序解释坐标，格式作用于刚插入的文本。它与批前坐标的多处替换不同，SDK 必须区分两种输入。此处只要求一个撤销单元和一次通知，不承诺失败时自动回滚。`flush()` 等待本地持久化，不代表远端已确认。

### 3.4 必须先解决的历史完整性问题

当前 `storeOp` 拒绝同作者较小的 stamp，`frontline` 只记录各作者最大 stamp；因此它只在**每个作者的已知历史为完整前缀**时可靠。Lamport stamp 允许跳号，不能凭 `stamp + 1` 补洞。批量 `apply` 不能再忽略单条失败。`OrderedSet::find` 的返回值要检查 ID 相等；`diff` 导出文本按显式长度，包含内嵌 NUL。

返回值至少区分 `Applied / AlreadyKnown / MissingDependency / Invalid / UnsupportedVersion / IdentityConflict / LimitExceeded`。同 ID 且内容相同才算重复；冲突应当停止。先解析和校验整批，再按因果顺序处理。第一版允许返回已接受前缀和失败下标，失败即停，持久化所接受的前缀，之后从真实版本续传。若发生无法保证内存状态一致的内部错误，丢弃会话实例，从最后确认的历史恢复。不能把 `beginGroup/endGroup` 当作数据库事务或回滚能力。

## 4. IO：在宿主定义接口，Core 只收发数据

接口草图（TypeScript，示意而非现有 API）：

```ts
type Bytes = Uint8Array
interface Store {
  load(docId: string): Promise<{ checkpoint?: Bytes; tail: AsyncIterable<Bytes> }>
  append(docId: string, accepted: Bytes, durableVersion: Bytes): Promise<void>
  installCheckpoint(docId: string, checkpoint: Bytes, at: Bytes): Promise<void>
}
interface Transport {
  send(frame: Bytes): Promise<void>
  incoming(): AsyncIterable<Bytes>
  close(): Promise<void>
}
interface AssetStore {
  put(id: string, data: Blob): Promise<void>
  get(id: string): Promise<Blob | undefined>
}
```

`Store.append` 的历史记录和对应持久版本必须原子提交；也可以只保存日志，恢复时重新计算版本。`Transport.send` 成功只表示交付给传输层，不等于远端落盘。附件单独存储，Core 中只保留稳定对象 ID，下载前可显示占位。宿主可以选不同的实现：

| 场景 | 持久化 | 通信 |
|---|---|---|
| 单元测试 | 内存日志 + 故障注入 | 可控制丢失、重复、重排的双端队列 |
| Web | IndexedDB；大附件可用 OPFS | WebSocket；多标签页可经 SharedWorker 协调 |
| 桌面/移动 | SQLite 事务或追加文件 + 原子替换 | 平台网络库 |
| 协作服务 | 数据库日志 + 对象存储快照 | WebSocket 会话；HTTP 拉取大快照 |

### 写入和恢复顺序

1. 本地编辑产生 `changes + patch`。UI 可立即显示，同时标记未保存。按文档顺序提交日志，成功后才允许对外发送该版本。不要让每次按键等待网络。
2. 远端数据先验证文档身份、协议和权限，再交 Core。把新接受的操作按本地接受顺序持久化，成功后才发送对应 ACK。批次重发必须幂等。不要因为来自远端就不保存，也不要在重连时遗漏要转发的历史。
3. 分开维护内存版本、持久版本、各对端确认版本。持久化失败时显示错误、限流或暂停新增写入，保留待重试数据；不得显示“已保存”、发送依赖未落盘历史的新操作或提前 ACK。需要严格零丢失的调用者等待 `flush()` 成功。
4. 打开文档：读取最近一份完整 checkpoint，重放尾部日志，恢复实际持久版本，再启动同步。检查点写到新位置并验证后切换引用，切换成功后才删已覆盖的日志。恢复时能回退到上一个有效检查点。
5. 首版用每个独立写入会话新的 ReplicaID，避免两个标签页争用相同 ID。若要复用，必须有独占写入和时钟恢复机制。单文档多标签页共享存储时要单写者或事务合并，避免覆盖其他会话的版本。长期再评估副本数量增长。

**可见文本、HTML 和 Markdown 都是导出格式，不是可继续协作的存档。** 历史 checkpoint 至少得能恢复原操作身份、锚点、删除、格式、撤销状态和版本。压缩日志不等于可以回收 tombstone。未定义离线副本、老锚点及撤销的保留策略之前，先不做历史 GC。

## 5. 同步：提供正确的数据包，不要求全网有序

V1 采用请求响应 + 每文档每方向一个在途批次。同步帧由宿主负责，操作负载由 Core 编解码：

```text
Request { docId, protocolVersion, durableVersion, maxBytes }
Changes { docId, batchId, base, target, payload }
Ack     { docId, batchId, durableVersion }
NeedSync / Unsupported / Rejected
```

- 接收方给出已有的真实版本。发送方在一致的持久历史上取差量，按 `(stamp, replicaID)` 排序，保证被引用内容先于依赖者。接收方可以有发送方未知的其他编辑，故要求 `current >= base`（逐分量包含），而非相等。`target` 只表示本批完成后的最低预期，不覆盖本地版本。
- 分页必须切因果闭合的前缀；下一页依赖上一页实际已确认版本。若只是拆网络字节帧，先重组并校验再交给 Core。不要以完整快照的版本确认第一页。
- 缺依赖、丢包、断线时，从实际持久版本重新请求；不无限缓存。多来源同步由同一文档队列串行合并。跨来源的独立操作无需全局排序。
- **限制**：`base + 最大 stamp` 无法证明发送方没有漏发中间操作。第一版可限定可信、由同一实现生成完整 diff 的对端。开放不可信多写者前，定义可验证的作者前驱（如 `prevAuthorStamp` 或另设连续作者序号）及批次因果依赖，服务端校验单写者归属和前缀。离线提交被拒需显式处理，不能静默删除已被后续编辑引用的操作。
- 首选带持久日志的中心中继服务，客户端仍可离线自主编辑；协议保留双向同步。服务端可用同一 Core 校验和生成 diff，账号、权限、路由和限额由服务实现。只转发 opaque bytes 的简单中继不能承诺内容级校验。
- 光标、选区、在线状态是有时效的独立消息，使用锚点、序号和过期时间，不进入文档历史。评论等需持久保存的协作内容另建数据模型。

## 6. 从 C++ 导出：只维护一套内核契约

### 6.1 三份独立的契约

1. **函数 ABI**：语言如何调用 Core、谁分配内存、错误从哪里取。优先 `extern "C"`、不透明句柄、定宽整数、指针加长度；不跨边界传模板、STL 容器、异常、虚函数对象和迭代器。
2. **数据格式**：操作批、版本向量和检查点如何长期读写。不能存内存地址、B+ 树布局、`variant.index()` 或 C++ 枚举的隐式序号。可以先用 Protobuf 等有稳定字段编号的 schema 实现；性能敏感再用真实文档基准决定是否更换。编解码和语义校验作为 Core 的无 IO 子模块只实现一次。
3. **网络协议**：消息封装、握手、鉴权、限流、确认和重传。更换 WebSocket 或数据库不应改变前两份契约。函数 ABI、文档格式、同步协议分别版本化。

### 6.2 C ABI 草图

```c
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct pcs_doc pcs_doc;
typedef struct { const uint8_t *data; uint32_t len; } pcs_view;
typedef struct { uint8_t *data; uint32_t len; } pcs_buf;
typedef int32_t pcs_status;

uint32_t pcs_abi_version(void);
pcs_status pcs_doc_create(pcs_view options, pcs_doc **out);
pcs_status pcs_doc_open(pcs_view options, pcs_view checkpoint, pcs_doc **out);
void pcs_doc_destroy(pcs_doc *doc);
void pcs_buf_free(pcs_buf *buf);

pcs_status pcs_doc_edit(pcs_doc *doc, pcs_view commands, pcs_buf *out_result);
pcs_status pcs_doc_apply(pcs_doc *doc, pcs_view changes, pcs_buf *out_result);
pcs_status pcs_doc_version(const pcs_doc *doc, pcs_buf *out_version);
pcs_status pcs_doc_diff(const pcs_doc *doc, pcs_view base, pcs_buf *out_changes);
pcs_status pcs_doc_checkpoint(const pcs_doc *doc, pcs_buf *out_checkpoint);
pcs_status pcs_doc_read_runs(const pcs_doc *doc, uint32_t begin, uint32_t end, pcs_buf *out_runs);
#ifdef __cplusplus
}
#endif
```

实际发布还需导出符号宏、调用约定、错误码表、能力查询和锚点转换函数。把 C ABI 的薄实现看作 Core 的最后一层，包含在 C++ 构建产物内部；所有高层类、异步 API、IO、平台适配都用宿主语言写。示例的长度是单次调用上限，大日志要分页或流式读写，不能要求一次分配整份文档历史。

- 输入 buffer 仅在调用期间借用。返回值由 Core 分配、由 `pcs_buf_free` 释放；有部分成功时错误结果也要能携带进度。禁止混用 DLL 与宿主的分配器。C++ 异常在 ABI 边界捕获，返回状态码。语言层使用 `dispose`/`defer`/`SafeHandle`，不依赖 GC 及时释放。
- 高频查询不必一律序列化。长度、位置转换等简单操作直接用标量；范围、批量命令、变更和快照用 buffer。不要每个字符或每个 piece 跨一次边界。返回操作包可由宿主直接写入磁盘或网络，不用拆成一堆 JS 对象再组装。
- WASM 和原生复用同一个 C 头文件和数据语义，但二者指针宽度、结构布局和分配方式不同。WASM 用 Emscripten 导出所需函数与分配入口，TS 包装指针、复制及释放，内存增长后重新取得视图；必要时给 WASM 提供纯标量访问器，避免手算结构偏移。先保留 Embind 跑现有 Demo，逐步切换。

| 交付对象 | Core 产物 | 宿主封装 |
|---|---|---|
| 浏览器、Node 起步 | `.wasm` + 加载器 | TS 类、类型声明、Worker、npm 包 |
| Windows、Linux、macOS | `.dll`、`.so`、`.dylib` 或静态库 + C 头 | C# P/Invoke、Rust FFI、Go cgo、Python cffi 等按需选一个 |
| iOS、macOS | 静态库 / XCFramework + 模块描述 | Swift 导入 C API，封装文档所有权 |
| Android | 按 ABI 发布 `.so` | Kotlin + 生成的或最薄的 JNI/C 桥，业务逻辑不写在桥里 |

### 6.3 跨语言最容易返工的选择

- **坐标**：现有 `char` 与 `char16_t` 的偏移单位不一样。建议首次产品规范固定 UTF-16 code unit，和 CodeMirror、DOM 一致。所有副本用同一单位解释锚点、区间、长度和对象。若操作负载文本采用 UTF-8，规定仅接受有效 Unicode、禁止切断代理对并明确不自动归一化；需要无损保留孤立代理项则改用显式 UTF-16LE 字节格式。字形簇移动交给 UI。
- **身份**：固定 UUID 字节顺序及比较规则，规定 Lamport 位宽和溢出行为。当前有 32 位时钟和组哨兵值，发布持久格式前决定保留值与升级路径；若导出 64 位整数，JS 用 BigInt 或二进制字段，不用普通 number。
- **富文本**：共用 `bool / int64 / double / string / bytes` 的拥有型值和稳定类型标签；明确区分“清除”“没有设置”和显式值。`StyleKey`、对象类型、继承与默认值形成有版本的产品 schema。`InlineObject` 只同步引用；段落头已经存在，段落属性语义需独立补齐，不把枚举项当作已实现功能。
- **兼容**：不支持且影响可见结果的操作应拒绝或协商降级，不能一路跳过却推进版本。维护固定的跨版本样例文件，至少验证原生生成 → WASM 回放 → 再导回原生。

## 7. 推荐目录与构建目标

```text
src/                         逐步整理，不先做全仓搬迁
  ...                        现有 CRDT、索引与 Document 门面
  codec/                     无 IO 的变更和存档编解码
  abi/                       C ABI 薄实现
include/pieces/pieces.h      发布的 C 头文件
spec/                        数据 schema、协议、兼容性样例
wasm/                        Emscripten 构建与过渡绑定
packages/ts/                 TypeScript 低层绑定、Document、Session
packages/storage-idb/        浏览器持久化实现
packages/transport-ws/       WebSocket 实现
packages/codemirror/         视图适配器
examples/                    编辑器、离线恢复和同步演示
services/                    可选协作服务，后续可独立仓库
test/                        C++ 测试、C ABI 测试和跨运行时语料
```

先建立 `pieces_core` 静态目标、`pieces_c` 原生公开目标和 `pieces_wasm` 构建目标。让测试链接同一个库而不是重复编译 `text.cpp`。ABI 层与 codec 放在 Core 发布物内部，不新增一套平台 C++ 框架。SDK 初期只需一个 npm 包的若干模块，出现独立使用需求再拆包。

## 8. 分阶段交付与验收

| 阶段 | 先做什么 | 通过标准 |
|---|---|---|
| M0 正确性 | 精确匹配副本，NUL 往返，批应用失败即停，重放和身份约束 | 缺依赖不误改其他副本；失败不越过缺口；多种合法投递顺序下文本、样式、锚点及后续撤销一致 |
| M1 可嵌入 | CMake 库、固定产品类型、最小可用 C ABI、版本化 ChangeBatch | 独立 C 程序及 TS/WASM 都能新建、编辑、导出、回放、释放；互换同一份带样式的样例 |
| M2 可保存 | DocumentSession、内存 Store、IndexedDB 日志与恢复、明确保存状态 | 离线编辑、刷新恢复、样式与对象引用可回放；写失败不误报；重启后继续与旧副本合并 |
| M3 可协作 | 请求响应同步、持久 ACK、断线恢复、基础服务鉴权、临时选区 | 两浏览器离线分别编辑后重连；三个副本转发；重复、分批、断线、ACK 丢失均可恢复，无缺口 |
| M4 可交互 | `readRuns`、增量补丁、IME 与选区、撤销分组、富文本适配 | 常规远端修改不做全文替换；多光标/中文输入不丢字；重叠格式及清除跨端一致 |
| M5 可发布 | 第二个语言 SDK、安装包、版本迁移、限制与观测、压力和故障测试 | 旧存档可读；未知语义明确失败；评估大文档下编辑延迟、同步流量、恢复耗时、历史与内存增长 |

**建议第一个里程碑演示**：在浏览器 A 写入 `a🙂b`、给 emoji 加样式、关闭重开；原生程序加载同一批历史，插入内容、撤销、导出增量；浏览器应用该增量，双方再继续编辑并最终一致。先用内存和本地文件交换字节，不接服务器。这个演示同时验证位置单位、样式值、身份、历史、导出和所有权，是最早暴露架构错误的方式。

第一版明确不做：通用插件系统、任意乱序单操作接收、跨端共享个人撤销栈、完整 Word 排版、无条件清理墓碑、所有平台同时发布。等首条交付路径能稳定恢复和合并，再按真实需求扩展。
