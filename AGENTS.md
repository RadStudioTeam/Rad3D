# Rad3D 开发入口

涉及手写笔、触控、拾取、草图图元、标注、吸附、约束或 Android 平板接入时，先读 [跨平台交互与草图开发规则](docs/06-interaction-rules.md)。该文档区分了现有实现与待建模块。不要假设规划中的目录、ABI 或测试已存在。

M0/M1 的首轮实现范围、回放入口与未验证项见 [M0/M1 报告](docs/reports/m0-m1-interaction.md)。M1 的共享拖动只接管单个选中直线；其余拖动继续走旧 Swift 路径。M3 进行中，第一阶段已把直线/弧/圆命中、选择切换和测量锚点移到 `core/interaction` 并默认接入 iPad，见 [M3 第一阶段报告](docs/reports/m3-shared-hit-selection.md)；多选成组拖动、完整端点传播/弧变径、笔迹识别、数值命令与 Android UI 选择仍未迁移。

Android M2 的构建/自检入口和模拟器证据见 [Android README](apps/android/README.md) 与 [M2 报告](docs/reports/m2-android.md)；Android 实体触笔设备、掌触/压力/倾角/悬停及跨端互读仍未验证。不要把合成 MotionEvent 或模拟器结果当成硬件验收。

M3 的 `PASS m3 selection=1 measure=1` 是 Android 上的共享 C ABI 原生冒烟，不是 UI 选择验收；改命中、选择或测量 ABI 时先跑 `build/interaction` 的 `interaction.selection`、iPad 模拟器自检和 Android 模拟器探针。

1. 开始前定位当前行为和测试。按规则第 7 节写明操作、命中优先级、固定量、可变量、失败恢复和验收样例。小改动可写在任务说明或提交说明里。
2. 平台层采集输入、绘制反馈、处理系统生命周期。可复用的几何判断和约束策略只维护一份。迁移前在现有职责最接近的位置修复并补回归，不为一个功能平行实现 Swift、Kotlin 和 C++ 三套算法。
3. 保持 Pencil 绘图和手指导航分离。预览不得修改正式文档。一次有效操作只产生一次撤销，取消或失败不写入。新增约束优先复用 [共享求解器](core/include/rad3d/constraints.hpp)。
4. 按规则第 8 节选择验证范围，报告实际运行的命令、结果和未验证项。区分模拟器、真机自检、真人持笔和跨端互读。涉及构建部署时参照 [iPad 计划](docs/05-ipad-plan.md)，不提交设备标识、签名材料、用户工程或原始笔迹。
