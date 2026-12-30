# Rad3D 技术架构设计

[通用三维建模架构与迁移计划（方向已批准）](10-production-architecture.md)

规划稿 v0.1 · [产品需求与样件](01-product.md) · [当前执行计划](engineering/plan.md)

## 1. 架构边界

主线采用 C++20、CMake、OCCT 精确实体和原生客户端。按 [iPad 专项计划](guides/ipad.md) 先验证 iPad，再接 Android。命令、文档、几何及草图求解已有共享实现；交互状态机已开始迁移，M3 共享层覆盖选择/多选、命中、端点传播与成组拖动、弧变径、笔迹识别、数值意图、标注锚点与腰形槽生成，iPad 默认使用、Android 以原生 C ABI 探针复用，见 [M3 完成报告](reports/m3-shared-interaction.md) 与 [M0/M1 报告](reports/m0-m1-interaction.md)。M4 增加共享三维选择 tap/最近 ID/面推拉投影，并通过同一 C ABI 验证 iPad/Android `.rad3d` 新建、板件编辑、回存和互读，见 [M4 报告](reports/m4-shared-picking-interop.md)；iPad Air 11-inch (M4) 真机自动验收与真机互读见 [真机报告](reports/ipad-m4-device-acceptance.md)。Android M2 的同一 CMake/JNI 最小验证见 [Android M2 报告](reports/m2-android.md)（模拟器已验证，实体触笔待验；Android 交互 UI 仍是最小直线演示，未接全部 M3/M4 工具；产品级移动验收未完成）。输入、图元与约束的职责和迁移顺序见 [跨平台交互与草图开发规则](06-interaction-rules.md)。下文为目标架构，实际 C ABI 以 [c_api.h](../core/include/rad3d/c_api.h) 和实现为准。

```mermaid
flowchart TB
    A[SwiftUI + UIKit] --> B[Objective-C++]
    C[Compose + Android View] --> D[JNI]
    B --> E[C ABI]
    D --> E
    E --> F[会话与交互状态机]
    F --> G[命令调度与文档事务]
    G --> H[草图与约束]
    G --> I[几何适配层]
    I --> J[OCCT]
    G --> K[工程存储与交换]
    K --> I
    I --> L[网格与拾取索引]
    L --> M[渲染场景]
    F --> M
    M --> N[Metal / Vulkan]
```

**不变量**

1. 工程中的 B-Rep 是精确实体的权威表示，网格仅用于显示和辅助拾取。导入 STL 独立标记为参考网格，禁止进入精确布尔流程。
2. UI、渲染器和插件都不能直接修改 OCCT 对象。只有经过验证的文档事务可以改变已提交模型。
3. 文档几何按毫米存储，内部角度用弧度，UI 显示度。右手系、Z 向上、双精度，渲染采用相机相对坐标和浮点缓冲。所有平台统一坐标转换测试。
4. 每次提交生成单调递增的 revision。撤销、重做同样产生新 revision。预览、选择和相机修改均不形成几何命令。

## 2. 技术决策与验证

| 决策 | 初始选择及理由 | 退出条件与替代 |
|---|---|---|
| 内核 | OCCT，使用官方发行标签固定源代码、补丁与工具链；保留建模、网格、数据交换等必需模块 | M1 以双端实机构建及 A/B 样件为准，裁剪可选模块前检查依赖 |
| UI | iPad 用 SwiftUI 管理页面、UIKit 采集笔事件；Android 用 Compose 管理页面、原生 View 接入触控 | 高频事件避开 UI 重组路径，平台差异仅在输入归一化层处理 |
| 渲染 | 优先评估 Filament 共用场景，iPad 用 Metal，Android 用 Vulkan | M1 比较轮廓、透明预览、拾取延迟、内存和包体；不达标用同一场景协议验证轻量原生后端，OCCT 视图可作桌面对照 |
| 草图 | 先支持受限几何关系和数值编辑，评估 PlaneGCS 的隔离构建、授权及性能 | 若无法独立分发，采用受限自研求解器，缩小 P1 约束组合并记录，不牺牲 P0 冲突检查 |
| 文档 | 自有轻量文档，保存 BREP 快照及草图；使用 XCAF 读取 STEP 名称与单位等元数据 | M1 对比 OCAF 事务和命名能力；M5 前避免长期维护两套权威文档 |
| 交付 | 核心和客户端暂拟 MPL 2.0，SDK 暂拟 Apache 2.0 | 经依赖、静态链接与商店条款复核后决定，当前文档不授予许可证 |

依据包括 [OCCT 平台、模块和许可说明](https://occt3d.com/dev/doc/overview/html/index.html)、[OCCT 源码及例外条款](https://github.com/Open-Cascade-SAS/OCCT)、[Filament 后端与构建说明](https://github.com/google/filament)。官方 ARM64 支持不保证具体 SDK 组合可用。官方[参数化草图组件](https://occt3d.com/components/parametric-sketcher/)单独评估，未计入免费依赖。

## 3. 模块和依赖规则

| 建议目录 | 职责与边界 |
|---|---|
| core/foundation | ID、单位、坐标变换、错误、容差、取消令牌，不依赖平台 UI |
| core/geometry | 隐藏 TopoDS、BRep 和算法实现，对外提供不可变 ShapeRef、测量、有效性与来源映射 |
| core/sketch、constraints | 局部平面、图元、约束图、区域识别、求解诊断，输出可转换的二维轮廓 |
| core/modeling | 解析命令、构造候选体、检查前后条件，返回变化集，不读写用户文件 |
| core/document、history | 文档版本、快照、撤销重做、引用跟踪及未来特征依赖 |
| core/interaction、selection | 输入状态机、工具推荐、吸附、命中排序、操纵柄 |
| core/exchange、storage | STEP/STL 适配、工程打包、校验、迁移和恢复 |
| renderer | 视口、网格缓存、线条、材质、选中、相机和 GPU 生命周期 |
| bindings、apps | C ABI、平台桥接、无障碍、文件选择器、系统生命周期（仅面向 iPad 与 Android） |
| tests、examples、scripts | 样件生成、回归、性能、跨平台读写及可复现构建脚本 |

核心不引用 Swift、Kotlin、Filament 或平台图形句柄。通过独立场景增量传递几何显示数据，渲染后端可替换。依赖检查禁止 UI 直接包含 OCCT 头文件。

## 4. 文档、命令与桥接

| 对象 | 必需字段与语义 |
|---|---|
| Document | documentId、schemaVersion、revision、units、实体/草图/网格集合、可选视图；复制工程换 documentId |
| Body | bodyId、name、shapeRef、shapeVersion、visible、localTransform；应用变换后只在一个位置生效 |
| Sketch | sketchId、局部坐标基、可选支撑面引用、图元和约束；MVP 固化支撑平面副本，宿主变化提示脱离关联 |
| EntityRef | bodyId、shapeVersion、拓扑类别、局部引用和可选来源；临时网格索引不得跨版本使用 |
| Command | commandId、类型、版本、baseRevision、目标引用、单位明确的参数、选项 |
| ChangeSet | 创建、替换和删除的对象、引用映射、前后快照、失效缓存范围、警告 |

**示例命令**。对圆形轮廓执行贯穿切孔，方向使用草图局部负法向。

```json
{
  "commandId": "cut-001",
  "version": 1,
  "type": "Extrude",
  "baseRevision": 3,
  "targetBodyId": "plate",
  "profile": {"sketchId": "hole", "regionId": "circle-1"},
  "mode": "cut",
  "extent": "throughAll",
  "direction": [0, 0, -1]
}
```

生产 ID 由应用生成，示例使用短名。命令同一会话内去重，重复确认返回已有状态。只重放已知版本；长度字段后缀 Mm，角度后缀 Rad。保存最终几何，避免跨内核版本重放改变旧工程。

| C 接口草案 | 调用约束 |
|---|---|
| rad_session_create / destroy | 句柄按会话隔离；销毁时停止接收请求，取消任务并等待资源释放 |
| rad_input_batch | 发送单调时间戳、指针 ID、工具类型、阶段、视口像素、压力与修饰键；保留按下与抬起 |
| rad_preview / rad_submit | 传入带长度的 UTF-8 命令数据，返回 taskId；调用结束前复制输入 |
| rad_cancel / rad_poll_events | 取消指定任务；拉取进度、提交、失败和场景变化事件，平台切回 UI 线程更新 |
| rad_scene_acquire / release | 获取只读缓冲与版本，GPU 使用完成后释放；禁止跨帧使用已释放指针 |

C 边界采用固定宽度类型、ABI 版本和结构长度。捕获 Standard_Failure、标准异常及未知异常，统一返回错误码、定位对象、可重试标志和本地化参数。不得跨边界抛异常或交换 STL 容器。平台负责文件权限，将外部文件导入应用临时目录，完成导出后再交给系统文件服务。

## 5. 计算与交互路径

### 从输入到提交

1. 平台将事件归一到视口逻辑坐标，像素比例另传给渲染与拾取。交互层区分绘制、导航、选择、预览和提交，笔划取消时恢复工具快照。
2. 用屏幕距离筛选投影点和边，结合网格 BVH 射线命中和遮挡计算排序，按工具过滤候选。尺寸和精确吸附回到解析几何求值。重叠时允许手动切换。
3. 拖动时仅更新局部网格或操纵柄。精确预览合并为最新请求，用 revision 与 previewSeq 丢弃过期结果。近似预览明确标识。
4. 确认时检查版本、目标类型、参数范围及引用。建模执行器在隔离副本上调用内核，检查算法状态、结果类型、有效性、实体数量及操作语义。
5. 取消、版本变化或检查失败则丢弃候选体。成功时在同一事务交换快照、记录撤销、更新选择与版本，再通知网格和保存队列。提交后用户想回退则执行撤销。

| 路径 | 实现要点 |
|---|---|
| 草图 | 局部二维图元构图，按模型容差合并端点，检测开口、重复、自交与嵌套；用包含关系区分孔和外环。吸附像素阈值不充当实体容差 |
| 约束 | 先在草图副本上增量求解，欠约束保留可移动自由度，矛盾或不收敛返回相关约束并保留最近可行解 |
| 拉伸与旋转 | 轮廓转 wire/face，调用 BRepPrimAPI_MakePrism 或 MakeRevol。贯穿长度依据目标沿方向的投影范围与容差余量计算 |
| 布尔与修饰 | BRepAlgoAPI、BRepFilletAPI、BRepOffsetAPI；检查 BRepCheck_Analyzer、空结果及无效壳。禁止静默扩大容差或删除失败边 |
| 文件交换 | STEPCAFControl 导入、STEPControl 或 XCAF 导出，记录单位转换和部分失败；STL 单独网格化，精细导出线性偏差 0.005 mm、角偏差 0.1 rad，标准导出 0.1 mm、0.5 rad。3MF 通过精细 STL 网格路径生成，画布网格独立 |

### 线程、渲染和内存

- UI 线程只处理输入及轻量状态。文档写入串行。MVP 默认同一内核执行队列处理几何、网格及依赖 OCCT 的序列化，耗时操作不会阻塞视口绘制。验证线程安全前禁止共享可变形体并发网格化。
- 渲染线程消费不可变场景。按 bodyId、shapeVersion、显示精度缓存三角形、边线与面 ID；移动中降低显示精度，静止后细化。设备或 Surface 重建时从 CPU 缓存恢复。
- 文件线程接收稳定字节进行压缩和写盘。相同工程只允许一个保存写入者，过期版本不得覆盖较新保存。不可中断的内核调用采用逻辑取消，返回后释放结果。
- 内存紧张先释放离屏细网格和预览，再压缩或落盘历史。导入前预估网格及解压成本，超过设备预算时拒绝并提示分割文件。M1 记录峰值、系统警告和缓存回收曲线后设设备预算。

## 6. 工程格式与恢复

```text
part.rad3d                      ZIP 容器
  manifest.json                 格式、最低读取版本、单位、revision、对象索引、校验值
  bodies/<id>.brep              每个精确实体的本地几何
  sketches/<id>.json            坐标基、图元、约束
  meshes/<id>.stl               已归一到毫米的参考网格
  preview.png                   可选缩略图
  features.json                 预留给支持历史的版本
```

1. 打开前检查路径、重复条目、文件数、展开大小和读写版本。拒绝路径穿越和超预算输入，先校验必需文件再创建临时文档。全部成功后替换当前会话。
2. 同目录写临时包，校验并刷新，保留最近有效备份，再使用平台支持的原子替换。对外部文件提供者先完成本地副本，写回失败则保留本地恢复入口。
3. 自动保存使用独立恢复区，首次脏修改后 5 秒内调度，后续修改合并且不无限推迟。进入后台尽快保存；只有完整落盘后才更新状态。较旧保存成功时若仍有新修改，继续显示未保存。
4. 重启按 documentId 和 revision 查找完整快照，提供恢复为副本、打开上次手动版本及放弃恢复三个选项。迁移只写副本，遇到未知必需特性拒绝编辑并保留原件。
5. MVP BREP 持久化前完成跨端、跨构建版本回读。若新版不兼容，保留旧读入器或提供转换工具。STEP 作为互通文件，不能替代草图和历史备份。

## 7. 参数化演进与错误处理

MVP 仅记录操作期间来源关系，换版后清除无效选择，重开时不依赖历史索引。1.0 为支持的命令建立特征有向无环图，修改后按依赖顺序重算受影响节点。先用生成、修改、删除关系定位子形状，再结合邻接、类型、方向和几何特征筛选。多解或缺失时暂停下游，显示最后有效模型和待重选引用。重建成功后整批替换。测试覆盖面分裂、合并、孔删除与对称多解。

| 错误码 | 产品行为 | 重点测试 |
|---|---|---|
| STALE_REFERENCE | 保留当前模型，请重新选择 | 预览中撤销、切换工程 |
| INVALID_PROFILE / CONSTRAINT_CONFLICT | 标出图元，保留编辑状态 | 微小开口、重复边、互斥尺寸 |
| OP_FAILED / INVALID_SOLID | 显示失败对象及可调整参数 | 超大圆角、零厚度、空交集 |
| OUT_OF_BUDGET | 中止新任务并释放临时数据 | 大网格及内存警告 |
| SAVE_FAILED / UNSUPPORTED_SCHEMA | 保留源文件，提示另存或升级 | 空间不足、写入中断、未来版本 |

## 8. 测试、构建与发布

- 持续集成执行共享核心构建、样件几何断言、命令回滚和格式迁移测试，并执行 Android ARM64 与 macOS/Xcode 的 iPad 构建。平台特有测试与真机验证分别记录，模拟器不能替代真机性能结果。项目不提供桌面产品版本。
- 固定 OCCT、编译器、SDK、NDK、CMake 和依赖校验值，记录裁剪配置。Android 输出原生库，iPad 以静态库或 XCFramework 验证，独立构建模拟器与设备切片。
- 夜间跑 A/B 双向互读、C 故障注入、重复编辑和畸形文件回归。比较解析尺寸、体积、有效性和实体数，避免依赖三角形顺序。失败案例归档最小输入、命令序列和版本。
- 发布保留第三方清单、许可证、修改源码、构建说明和可替换 OCCT 的重建材料，独立环境演练重建。针对静态链接、签名和应用商店分发完成专项审查。未解决时不进入商店发布。
- 性能仅记录本地耗时、内存和设备档位，诊断包由用户主动导出，默认排除工程、文件路径及原始输入。
