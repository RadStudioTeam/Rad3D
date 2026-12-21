# iPad 工作区与独立草图对象阶段报告

2026-12-21 · Rad3DiPad · 模拟器与 iPad Air 11 英寸（M4，iPadOS 27.2.1）

本轮以 Shapr3D 对话截图（[草图模式](../references/shapr3d-sketch-mode.png)、[三维模式](../references/shapr3d-model-mode.png)）为参考，把画布中心的工作区、视角立方体、草图几何约束、就地尺寸标注和独立草图对象管理接入 iPad 端，并接入共享 OCCT 内核。

## 实现

### 左右浮动工具栏与视角立方体

- 移除底部密集按钮栏；草图状态左侧为退出/平面/自动直线弧/尺寸/拉伸/成型/撤销/对象，三维状态为草图/推拉/圆角/倒角/抽壳/变换/布尔/撤销/对象。左右手布局仍可交换两侧工具栏。
- 右侧为视角立方体、六向视图、缩放、网格、适配与平移；草图状态显示标注、吸附开关、约束计数与约束面板。
- `ViewCube` 用与 Metal 视口相同的 yaw/tilt 投影六个面，可见面可点击，六个正视方向共用 `Direction.camera`。三维视口、网格和草图画布统一为深色主题。

![三维工作区与可点击视角立方体](../references/simulator-viewcube.png)

### 草图几何约束与尺寸标注

- Apple Pencil 仍是草图唯一绘制输入；一笔识别直线/圆弧/整圆，连续线可在已有开放轮廓端点续画，也可另起独立轮廓。
- 接近水平/竖直的直线绘制会自动加入 H/V 约束；圆自动加入半径约束。
- 选择草图图元（端点、边、圆）后，右侧约束按钮按选择实时启用：水平、竖直、重合、等长、平行、垂直、同心、相切。约束求解复用了核心 `constraints::add` / `editPoint` / `editDimension`。
- 尺寸按钮可编辑选中直线长度或圆半径；画布就地绘制尺寸线、箭头和长度/半径标签，约束列表展示引用并可移除约束。
- 被拉伸特征引用的草图尺寸修改后，会在同一撤销步骤内重建实体；删除被引用草图会被拒绝，未引用草图可独立删除。

### 直线/弧默认两点直线与点按尺寸修正

- 「直线/弧」现在把**两点直线作为默认结果**：落笔点作为起点、当前笔尖作为终点。判别前先对重采样笔迹做两次轻量平滑；只有轨迹显著偏离弦线、圆弧拟合残差明显优于直线拟合且转角一致时才识别为弧，闭合环才识别为圆。这样不会因单一角度门槛或抖动造成的换向而把真实手绘弧全部拒掉，轻微弯曲/抖动/倾斜的自由轨迹仍生成起点到终点的直线。
- 圆弧几何保持与笔迹贴合：识别结果返回**同一拟合圆上的起点、弧中点、终点**，不再把起点/终点各自吸附到网格后再拿拟合中点做三点定弧（三点不共圆会使重建弧明显偏离原笔迹）。若起点靠近已有顶点，则整段平移贴合该顶点，圆半径和弧长保持不变。
- 绘制中显示从落笔点到当前点的实时直线与长度标签（mm）；明显圆弧/圆仍显示笔迹。旋转画布时笔迹、实线和尺寸均使用同一坐标变换。
- 每条完成的直线段/圆都有一个可点按的尺寸标签（开启「标注」时）；点按标签（Apple Pencil 或手指）直接打开尺寸编辑，不需要先选边。首次修改会添加固定长度/半径约束，已有尺寸则更新该约束并求解，必要时重建引用实体。
- `--verify-kernel` 增加识别阈值自检：34° 浅弧被归为直线，69° 圆弧及带抖动的圆弧识别为弧，完整闭合轨迹识别为圆；并验证拟合弧的起点/中点/终点位于同一源圆上、误差 < 0.05（测试坐标单位）。`--verify-ui-flow` 的 100→120 尺寸编辑改为调用尺寸标签的 `dimensionTapped` 路径。

![真机上的约束草图、自动约束徽标和尺寸标注](../references/device-constraints.png)

### 独立草图对象管理

- 新增 C ABI：`rad3d_sketches_json`、`rad3d_sketch_next`、`rad3d_sketch_form`。草图可作为文档对象独立创建、编辑、复制、重命名、显隐、删除、保存重开；约束与尺寸修改可重建引用特征，且不会因新增无关草图而分离特征历史。
- Swift 侧新增 `SketchModel.swift`：`SketchSnapshot`/`SketchProfile`/`SketchConstraint`/`Draft`、Pencil 草图表面、约束选择与 JSON 桥接；新增 `WorkspaceControls.swift`：视角立方体、浮动工具栏控件和三维草图轮廓叠加。
- 「对象与历史」面板列出草图对象（平面、轮廓数、约束数、已建模状态），提供编辑、显隐、复制、重命名、删除和新建 XY 草图；实体与特征历史也在此集中管理。
- 退出草图后，可见草图以投影线框叠加在三维视口上；草图对象管理继续保留显示状态。`--show-workspace` 自检演示中两个独立草图均保持可见，实体为 100×50×6 mm、体积 30000 mm³。

![真机上的对象与历史面板](../references/device-library.png)

![真机三维工作区，独立草图保持可见](../references/device-workspace.png)

## 验证

| 检查 | 结果 |
|---|---|
| macOS CTest（含新增 `geometry.sketch_api`） | **27/27 通过** |
| 模拟器 Release 内核与 Metal 拾取 | 10 轮建板体积 23482.407105255374 mm³；`plate/files/free/pushPull/stroke/mixed/sketch=ok`；六向拾取、板厚 6 mm、孔径 10 mm、顶点距 74 mm |
| 模拟器保存重开、STEP/STL 回读 | `PASS reopen STEP STL` |
| 模拟器 UI-flow | `PASS ui-flow sketches=2 objects=copy/rename/visibility/delete constraints=4 dimension=100->120 rebuild=ok undo=ok viewCube=ok` |
| 真机签名安装与启动 | 通过；iPad Air 11 英寸（M4，iPadOS 27.2.1），Debug 签名版 |
| 真机内核/拾取/重开 | 同上全部通过；`sketch=ok` 包含约束求解、尺寸重建与独立草图 API |
| 真机 UI-flow | 同上全部通过；模型 100×50×6 mm，体积 30000 mm³；5 条约束 + 圆半径约束 |
| 直线/弧识别与点按尺寸修正 | 模拟器与真机内核 `stroke=ok`；尺寸标签路径 UI-flow 通过；新截图 [真机约束草图](../references/device-constraints.png) |
| 真机截图 | [约束草图](../references/device-constraints.png)、[三维工作区](../references/device-workspace.png)、[对象与历史](../references/device-library.png) |

复验命令：

```sh
cmake --build build/mac --target rad3d_verify -j 4
ctest --test-dir build/mac --output-on-failure
./scripts/build-ipad.sh iphonesimulator
./scripts/build-ipad.sh iphoneos
./scripts/test-ipad.sh
./scripts/test-ipad-device.sh <设备 UDID> <开发团队 ID>
```

`test-ipad.sh` 与 `test-ipad-device.sh` 现在额外运行 `--verify-ui-flow` 并检查 `PASS ui-flow` 前缀。真机/模拟器自动化通过同一组 `ContentView` 状态方法驱动约束、尺寸、对象管理和撤销；不是用截图识别代替测试。

## 边界

- 没有完成：修剪/延伸、角度约束输入 UI、样条/椭圆/偏移等更多草图图元、面关联参数重定位、导入、项目首页/回收站、性能基线。
- 未自动覆盖：实体 Apple Pencil 的笔触手感、掌触过滤、系统文件选择器交付/取消、真实人工按压按钮的触觉与误触表现；这些仍需在真机上人工验收。
- 直线/弧的阈值与点按命中由同一几何计算与自动化 `dimensionTapped` 路径覆盖；真机上的实体笔轨迹与手指点按标签仍需要实际手测。
- 本轮 UI-flow 的“圆”是界面状态流直接生成的草图对象，不是物理笔迹；Pencil 识别算法仍由合成轨迹测试覆盖。
- 仅完成当前开发分支的本地真机部署，未发布 App Store；iPad 与 Android 仍未发布。
