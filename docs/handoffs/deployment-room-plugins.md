# 部署 Python 房间插件

- 状态：REVIEW
- CONTRACT-CHANGE-REQUEST：现有插件目录增加 `python` 处理器及只读输入声明。调用经现有房间 API 和 Agent 工具 RPC，结果增加 `plugin_output`。

Linux 容器部署时叠加 `deploy/docker-compose.room-plugins.yml`，用 `ROOM_DEPLOYED_PLUGINS_DIR` 指向运维审查后的插件目录。示例见 `deploy/room-plugin-examples/document-outline/`。清单使用 `handler: python` 并选择 `document` 或 `recent_messages` 输入，`plugin.py` 提供 `handle(snapshot)` 并返回 JSON 对象。

Core 将处理器、输入、版本与代码摘要固定在安装绑定。变更绑定须以新插件 ID 重新安装与授权。运行器通过私有 Unix 套接字接收快照，没有网络、数据库连接或模型密钥。内部进程受只读文件系统、资源上限和执行超时约束。成员和 Agent 仍按现有授权调用。回归覆盖按成员授权、Agent 工具调用和插件停用后拒绝。
