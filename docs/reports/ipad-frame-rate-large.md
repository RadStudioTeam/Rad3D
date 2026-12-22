# Q01 首轮大模型：约 10 万三角面 / 60 秒真实 MTKView 绘制

2026-12-22 · [小模型帧率探针](ipad-frame-rate.md) · [内存探针](ipad-memory-12.md) · [移动端交付计划](../07-mobile-delivery-plan.md) · [当前状态](../../STATUS.md)

## 结论

新增 `--verify-frame-rate-large`：应用在临时目录生成一个闭合 UV 球 STL（200×250，生成 **100,000** 个三角面），通过共享 C ABI 导入为 mesh 实体，真实 3D 视口按约 120 Hz 合成相机 yaw 更新驱动 60 秒，记录 `PlateView.draw` 的真实 `MTKView` 绘制时间戳。

真机（iPad Air 11-inch (M4)、iPad Pro 级刷新率、Debug 测试构建）：

```text
PASS frameRateLarge triangles=99750 generated=100000 frames=3601 fps=60.0 p50ms=16.7 p95ms=16.9 seconds=60.00 importSeconds=0.11 bodies=1 target=100000 syntheticCamera=1
```

- **60.0 FPS**、P50 **16.7 ms**、P95 **16.9 ms**（60.00 秒）；达到 Q01 的 60 FPS / P95 ≤20 ms 数值目标。
- 渲染三角面 **99,750**（生成 100,000；球面极点处有 250 个退化面未进入场景网格），仍属约 10 万面量级。
- 导入耗时 **0.11 s**（mesh 实体；不是 STEP B-rep 导入，不含 OCCT 布尔/圆角）。
- 同一探针在 iPad 模拟器（Release）：

```text
PASS frameRateLarge triangles=99750 generated=100000 frames=3465 fps=57.8 p50ms=16.7 p95ms=23.1 seconds=59.91 importSeconds=0.21 bodies=1 target=100000 syntheticCamera=1
```

模拟器 **57.8 FPS / P95 23.1 ms**，未达 60 FPS 与 P95 ≤20 ms 目标；说明该工作负载对运行环境敏感，不能把真机结果外推到模拟器或其他设备。

**这不是完整 Q01 验收**：相机由合成状态驱动，不是真实手指/Apple Pencil 旋转；只有一次 60 秒运行，没有多轮冷热/温度/低电量样本；模型是 STL mesh 实体，不是 B-rep 特征重建后的 10 万面装配；没有测 GPU 时间、掉帧分布或 Android。只能记为“真机首轮大网格合成旋转探针达到数值目标”。

## 实现

- [c_api.h](../../core/include/rad3d/c_api.h) / [c_api.cpp](../../core/api/c_api.cpp)：新增 `rad3d_import_stl(source, revision, path)`；只接受 `.stl`，在会话副本上导入，源会话不变；与 `rad3d_import_step` 一样校验 revision 与扩展名。
- [Rad3DCoreBridge.h](../../apps/ipad/Bridge/Rad3DCoreBridge.h) / [Rad3DCoreBridge.mm](../../apps/ipad/Bridge/Rad3DCoreBridge.mm)：`importSTL:revision:error:`；[Rad3DApp.swift](../../apps/ipad/Rad3D/Rad3DApp.swift) `PlateSession.importSTL(from:)`。
- Mesh 实体没有 B-rep 精确属性，`Solid::metrics()` 会拒绝；因此 `importSTL` 不走通用 `snapshot`（它调用精确体积），而是用同一 `scene()`/`items()`/sketches 构造 `PlateState`，体积用网格有符号体积计算。**该路径仅用于 Q01 探针，产品 UI 的导入菜单仍只接 STEP**；不要把 STL 导入当作已开放的产品功能。
- `--verify-frame-rate-large`：`makeHighPolySphereSTL` 生成二进制 STL；`RAD3D_FRAME_SECONDS` 控制时长（默认 60，5–120）；`frameRateAnimation(duration:)` 复用真实 draw 时间戳；报告 `frame-rate-<run>.txt`。
- [test-ipad-frame-large.sh](../../scripts/test-ipad-frame-large.sh)：重建/安装、传 `RAD3D_FRAME_SECONDS`、拉取报告；**不**接入日常快速套件。

## 证据

- 真机：`build/ipad-frame-large/51352C96-38E0-4F34-A59C-D0279A566CCE/frame-rate.txt`；完整日志 `build/m23-ipad-frame-large-device.log`；命令 `./scripts/test-ipad-frame-large.sh <UDID> <TEAM> 60`。
- 模拟器：`build/ipad-frame-large/simulator-60s.txt`；运行 `--verify-frame-rate-large`、`RAD3D_FRAME_SECONDS=60`，samples 在 `build/ipad-samples/FA300A7F-7149-4993-8CDB-B5DCCBD2C05E`（同一构建的常规套件）。
- 主机 macOS CTest **35/35**；模拟器常规套件通过。

## 尚未完成 / 下一步

- 真实手指/触笔旋转 60 秒、多轮样本、不同设备与刷新率（Q01 完整）；GPU 时间/掉帧/温度/低电量。
- 10 万面 B-rep/装配的可编辑模型，而不是单个 STL mesh；STEP 大装配导入与内存。
- Q02 输入反馈、Q04 真实混合 30 分钟、Q05/Q06、真实系统 picker/强杀、异构 CAD 内核与 Android。
- 视口复用后的 30 分钟带诊断长稳：一次尝试在 949 秒时因设备锁屏/挂起中断，只有部分进度数据，见 [视口复用报告](ipad-viewport-reuse.md)。
