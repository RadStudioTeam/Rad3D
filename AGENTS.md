# Rad3D 开发入口

## 长期交互基线

- 新增或修改草图功能时，先读 [草图样式规范](docs/sketch-style-tokens.md)，所有画布图元、预览、手柄、吸附和浮动标注统一复用 `SketchStyle.swift`。新增视觉角色须同步补充规范和样式定义。提交前执行 `python3 scripts/check-sketch-style.py` 做样式 token 静态检查，并运行 iPad 自检（`scripts/test-ipad.sh` 中的样式规则、自由测量显隐与旋转文字断言）及模拟器截图核验实际显示。

- 草图编辑的确认、取消、模式切换和辅助操作必须用独立小图标贴在手柄或当前操作点旁，随缩放、旋转和拖动定位。禁止在屏幕角落、侧栏、底栏或独立面板设置确认框。左侧一级工具使用一个图标和最多两个字，有二级选项时在图标右下角显示三角，点按展开。

- 草图、建模、变换和后续工具统一遵守 [基础手势与非模态编辑](docs/06-interaction-rules.md#基础手势与非模态编辑)。画布选取、绘图和辅助操作使用 Pencil。单点按点、边、面命中，双击实体选整个实体，手指或 Pencil 点空白清除选择。手指负责导航。
- 草图、实体和变换的尺寸、坐标、角度、约束数值及阵列数量统一使用紧贴手柄或标注的画布内浮动计算器（iPad 复用 DimensionPad），保留 Pencil 拖动。禁止独立编辑页、模态弹窗、系统数字键盘和侧栏数值输入框。工具按类别逐项显示独立图标。每次改动都复查手势互斥、空白取消、防误画及撤销边界。

## 开发资料

涉及手写笔、触控、拾取、草图图元、标注、吸附、约束或 Android 平板接入时，先读 [跨平台交互与草图开发规则](docs/06-interaction-rules.md)。该文档区分了现有实现与待建模块。不要假设规划中的目录、ABI 或测试已存在。

M0/M1 的首轮实现范围、回放入口与未验证项见 [M0/M1 报告](docs/reports/m0-m1-interaction.md)。M1 的共享拖动只接管单个选中直线；M3 共享交互迁移已完成，见 [M3 完成报告](docs/reports/m3-shared-interaction.md)：选择/多选、端点传播、弧变径、笔迹识别、数值意图、标注锚点与腰形槽生成已在 `core/interaction`，iPad 默认使用，旧 Swift `SketchMotion`/`EdgeMeasurements.legacyCommand` 仅作兜底。M4 共享收尾见 [M4 报告](docs/reports/m4-shared-picking-interop.md)：三维选择 tap/最近 ID/面推拉投影已共享，iPad/Android 通过同一 C ABI 完成 `.rad3d` 新建、板件编辑、回存与互读；iPad Air 11-inch (M4) / iPadOS 27.2.1 真机自动验收见 [真机报告](docs/reports/ipad-m4-device-acceptance.md)（kernel/pick/reopen/ui-flow 与真机互读通过，含合成推拉预览截图）。**Android 交互画布仍是 M2 最小直线草图，未接多选/弧/笔迹/数值/三维编辑 UI；没有人工 Apple Pencil 触控/手感、Android 实体触笔或真机性能；M4 产品级移动验收未完成。**

Android M2 的构建/自检入口和模拟器证据见 [Android README](apps/android/README.md) 与 [M2 报告](docs/reports/m2-android.md)；Android 实体触笔设备、掌触/压力/倾角/悬停及产品 UI 跨端互读仍未验证；C ABI 文件级互读与 iPad 真机自动验收见 [M4 报告](docs/reports/m4-shared-picking-interop.md) 和 [真机报告](docs/reports/ipad-m4-device-acceptance.md)。不要把合成 MotionEvent、真机合成数据或模拟器结果当成人工触笔验收。

M3/M4 的 `PASS m3 selection=1 measure=1`、`PASS m3 motion=1 edit=1 recognition=1 slot=1`、`PASS m4 solid3d=1` 是 Android 上的共享 C ABI 原生探针，不是 UI 选择/编辑验收；改共享几何、选择、运动、识别、数值或三维 intent ABI 时先跑 `build/interaction` 的 7 个 `interaction.*` 测试、iPad 模拟器自检和 Android 模拟器探针。跨端 `.rad3d` 往返用 `./scripts/test-interop.sh`（需启动 iPad 模拟器和 Android 设备/AVD；自动结果见 [M4 报告](docs/reports/m4-shared-picking-interop.md)）。

1. 开始前定位当前行为和测试。按规则第 7 节写明操作、命中优先级、固定量、可变量、失败恢复和验收样例。小改动可写在任务说明或提交说明里。
2. 平台层采集输入、绘制反馈、处理系统生命周期。可复用的几何判断和约束策略只维护一份。迁移前在现有职责最接近的位置修复并补回归，不为一个功能平行实现 Swift、Kotlin 和 C++ 三套算法。
3. 保持 Pencil 绘图和手指导航分离。预览不得修改正式文档。一次有效操作只产生一次撤销，取消或失败不写入。新增约束优先复用 [共享求解器](core/include/rad3d/constraints.hpp)。
4. 按规则第 8 节选择验证范围，报告实际运行的命令、结果和未验证项。区分模拟器、真机自检、真人持笔和跨端互读。涉及构建部署时参照 [iPad 计划](docs/05-ipad-plan.md)，不提交设备标识、签名材料、用户工程或原始笔迹。
