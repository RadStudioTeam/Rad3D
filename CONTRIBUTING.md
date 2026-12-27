# 参与 Rad3D

感谢你改进 Rad3D。提交贡献前，请先阅读 [开发指南](DEVELOPMENT.md)、[技术架构](docs/02-architecture.md) 和 [跨平台交互规则](docs/06-interaction-rules.md)。

## 选择任务与提交审查

[English contributor guide](docs/engineering/quickstart.en.md) · [任务表](docs/engineering/plan.md) · [目录地图](docs/engineering/structure.md) · [评审标准](docs/engineering/review.md)

1. 选一个边界清楚的问题，注明任务编号、平台、基线和预期。兼容性、跨平台行为、外发权限或公开接口有变化时先提交[决策说明](docs/templates/decision.md)供审查。
2. 在自己的分支保留最小复现与失败证据。公开报告使用合成样件，避免附带私人路径或用户文件。文档贡献按文档审查即可。
3. 提交说明可复制[工作单](docs/templates/task.md)，附[验证记录](docs/templates/evidence.md)。把缺设备、依赖缺失、未运行和实际失败分开。审查人按影响核对行为、回退与未覆盖风险。
4. 合并后由任务维护者更新执行计划和报告索引。影响对外承诺时再同步 STATUS、CHANGELOG 和双语入口。合并不等于发布。

## 许可

除另有书面声明外，你向本仓库提交的贡献按 [Mozilla Public License 2.0](LICENSE) 提供。提交即表示你有权按该许可提供这些内容，并同意接收者以 MPL-2.0 使用它们。

- 不要提交无权再许可的代码、素材、字体、图标或用户工程。
- 引入第三方代码时，保留其原有版权和许可证，并同步更新 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) 与 `licenses/`。
- 新增或修改的源码文件须保留 MPL-2.0 Exhibit A 声明。可用 `python3 scripts/check-licenses.py` 检查。
- 品牌名称与标志不因代码贡献而转移，使用约定见 [docs/brand/README.md](docs/brand/README.md)。

## 提交说明

请说明改了什么、为什么这样改、影响哪些平台、实际运行了哪些检查及结果，并区分已验证和未验证的部分。不要在公开 Issue、PR 或群组中上传私人工程、设备标识、签名材料或原始笔迹。
