# 工程文档重整 · 主机基线

基线为 19f3eaf 加现有未提交工作区，包括核心与测试修改。AppleClang 21.0.0，OCCT 8.0.2，Release。按[开发指南](../../DEVELOPMENT.md)第 1、2 节分别配置独立目录并构建，执行下列命令。

| 命令 | 结果 |
|---|---|
| `ctest --test-dir build/docs-quickstart --output-on-failure --no-tests=error` | 7/7 |
| `ctest --test-dir build/docs-host --output-on-failure --no-tests=error` | 40/40，含共享交互 |

本次仅验证主机入口，未构建平板，未复现生产架构 T2–T8。未固定可发布候选，不能用于签收移动版本。
