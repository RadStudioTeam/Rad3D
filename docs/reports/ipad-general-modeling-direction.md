# 方向纠正：iPad 是通用建模工具，移除预制安装板入口

2026-12-22 · [移动端交付计划](../07-mobile-delivery-plan.md) · [iPad 计划](../05-ipad-plan.md) · [当前状态](../../STATUS.md)

## 用户反馈与结论

用户指出目标是**通用建模工具**，不应把预制板框（安装板向导/固定模板）当成产品路径。该反馈成立：安装板 A 只是验收样件和测试夹具，不能成为新建工程时的模板选择，也不能让产品看起来像专用安装板工具。

## 本次纠正

1. **从 iPad 产品 UI 移除安装板向导入口**：删除「输入」菜单中的「使用安装板向导 / 自由建模」切换、三步板坯参数面板、板坯步骤标题与相关 `execute` 路径；删除产品默认标题「传感器安装板」和空态「从板坯开始」文案。
2. **统一为空白通用建模入口**：新建工程/新建后空态只显示 XY 草图与通用工具；打开旧工程也进入通用三维/草图编辑器（`free` 保持 true），不再出现板坯步骤条。
3. **保留 A/B/C 仅作验收样件与内部测试夹具**：`rad3d_create_mounting_plate`/`rad3d_plate_next`、`--verify-kernel` 的板件内核对照、`--verify-reopen` 的旧 `安装板验证.rad3d` 和 `--verify-file-delivery` 的板件交付样件继续保留为自动化测试，不作为产品入口或新建模板。向导相关产品 UI 已删除。
4. **修复通用草图工程的保存门槛**：原 `empty` 判断使用 `step == 0 && bodies.isEmpty`，导致只有草图、还没成实体时「保存」不可用（这是旧向导逻辑遗留）。现在 `empty` 按是否有实体或草图判断，**只有草图的通用工程可以保存**；STEP/STL 导出仍要求至少一个实体。
5. **保留并整合并行的手指导航改动**：工作区中已有的单指旋转、双指平移、双指捏合缩放改动（`Camera.drag`、`PlateView.moveCamera`、`verifyPicking navigation=true`）保留，不覆盖；产品不再有「平移」模式开关。文档的手势描述同步修正。

文件菜单/工程管理、文件交付夹具和真机自动套件保持可用；iOS 真机仍以 Debug 构建部署。

## 通用建模路径现状

产品入口已是通用路径：

- 空白 XY 草图起笔，自动识别直线/圆弧/圆；手指导航与 Apple Pencil 绘制分离。
- 任意草图轮廓的约束（H/V、重合、等长、平行、垂直、同心、相切）、尺寸输入与 `EdgeMeasurements` 拖动/数值编辑。
- 闭合草图拉伸、合并拉伸、定深/贯穿切除、旋转成型；在所选平面/面上新建草图；圆角、倒角、抽壳、推拉、平移/旋转/镜像/阵列、布尔与对象/特征历史。
- 工程 `.rad3d` 的本地保存/重开、恢复副本、Files 副本导出/导入、复制/重命名/移入回收站/恢复、STEP/STL 导出。

**本轮后续已补上通用建模 A 样件自动验收**：`--verify-general-modeling` 从空白 XY 草图开始，用同一组 `ContentView` 状态方法完成 80×50 矩形→6 mm 拉伸→顶面 Ø10 圆草图→贯穿→四选四竖边 R3 圆角→厚度/孔径测量→撤销重做→保存重开→STEP/STL，全程不调用安装板向导或 `rad3d_create_mounting_plate`/`rad3d_plate_next`。输出 `PASS generalModeling ... volume=23482.407105255377`，模拟器与 iPad Air 11-inch (M4) 真机均通过，详见 [通用建模 A 自动验收](ipad-general-modeling-a.md)。随后 C 首轮（[报告](ipad-general-modeling-c.md)）和 B 首轮（[英寸 STEP 导入/副本切槽/隐藏/仅导出新体](ipad-step-import-b.md)）也通过模拟器与真机；人工 Apple Pencil 从空白工程完成 A、真实 Files picker/多实体第三方 STEP、强杀/30 分钟与性能仍未实测，下一步是这些真实路径，而不是再加模板/向导。

## 验证

- `./scripts/test-ipad.sh`：iPad 模拟器 Release 完整套件通过：
  - `PASS faces=... projection=true navigation=true`
  - `PASS sessions=10 ... plate=ok files=ok free=ok pushPull=ok ...`
  - `PASS reopen STEP STL`
  - `PASS fileDelivery ... copy=1 rename=1 trash=1 restore=1 ...`
  - `PASS ui-flow sketches=2 ... dimension=100→120 rebuild=ok undo=ok ...`
- `./scripts/test-ipad-device.sh <UDID> <TEAM>`：iPad Air 11-inch (M4)，iPadOS 27.2.1 (24B156)，Debug 重建/安装后同一套 kernel、pick（含 `navigation=true`）、reopen、fileDelivery、ui-flow 全部通过；报告在 `build/ipad-device/A3D01C87-EB52-429A-8A87-FC44139FF277/`。
- 主机/共享 C++ 测试未改动（interaction 7/7、macOS 34/34 的上一轮结果仍适用；本轮 Swift UI/Viewport 改动由模拟器与真机套件覆盖）。

## 仍未完成 / 下一步

- 人工 Apple Pencil 从空白工程做 A、真实 UI 取消/强杀后的 C、真实文件选择器/多实体第三方 STEP 和手感/性能（Q01–Q06）仍待上机；C 的过大圆角拒绝、自动保存/恢复副本读取已由 [C 首轮报告](ipad-general-modeling-c.md) 自动覆盖，B 首轮自动路径见 [B 报告](ipad-step-import-b.md)。
- 旧 `安装板验证.rad3d`/板件内核命令仍留在测试链中；后续可把测试夹具与产品代码进一步隔离/改名，但不再暴露为产品入口。
