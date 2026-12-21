# M0 · Windows x64 验证记录

本次完成开发计划中 Windows 核心工程与工具链验证。未完成移动端环境、试用访谈及全部样件准备，M0 尚未整体结项。

| 项目 | 实测结果 |
|---|---|
| 编译器及 SDK | MSVC 19.44.35228.0，Windows SDK 10.0.26100.0 |
| 构建 | VS 2022 Build Tools，CMake 3.31.6-msvc6，C++20，Release x64 |
| 几何内核 | conda-forge win-64 OCCT 8.0.2 novtk_hb4c1897_101，预编译动态库 |
| 依赖 | micromamba 2.10.0，离线重建后核对 41 个包的 URL 和 SHA-256 元数据与锁文件一致 |
| 复验 | scripts/windows.ps1 -Offline，默认 MSBuild 调度，清理重编成功，未见编译警告，CTest 3/3 通过 |

初次尝试并行 MSBuild 时停在启动阶段，已停止该次任务。最终脚本不强制并行。初次安装使用在线求解，锁文件恢复在本机缓存上验证，未在另一台空白机器试装。

| 测试 | 断言与观测 |
|---|---|
| geometry.plate | 80 × 50 × 6 mm，中心贯穿孔直径 10 mm，外角半径 3 mm。有效实体 1 个，体积 23482.4071053 mm³。尺寸误差阈值 0.000001 mm，体积相对误差阈值 1e-8 |
| geometry.step | 写入后由 OCCT 重新读取，实体数、外形尺寸与体积显示值相同。尺寸误差阈值 0.01 mm，体积相对误差阈值 0.1% |
| geometry.invalid | 拒绝零、负数、正无穷和 NaN 尺寸 |

[生成的 STEP](../../build/windows-x64/mounting-plate.step) · [最近一次本地 CTest 日志](../../build/windows-x64/Testing/Temporary/LastTest.log)

本次采用固定样件验证，未实现交互式建模。STEP 同内核回读不代替独立 CAD 验收。下一阶段需补 B 英寸样件、显示压力场景、独立回读和双端真机记录。
