# Handoff: CI-20261206 专项回归接入

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责 Agent：QA/COORD
- 分支 / 提交：agent/core/m2-h05-gap-version / 9631c1d
- 开始时间：2026-12-06
- 完成时间：2026-12-07（最终代码 head CI 通过，COORD 合并审查完成）

## 完成内容

- 新增 `scripts/test-specialty.ps1 -Docker`，使用随机命名的独立 Compose project、数据库卷和网络串行执行专项测试。
- 已接入 `room_chat.py`、`room_roles.py`、`web_account_invitations.py`、`request_limits.py`、`login_proxy.py`、`room_agent_tools.py`、`room_plugins.py`、`document_review.py` 和 `event_notifications_guard.py`。
- 场景保持 Worker 停止，避免测试竞争 Job 租约；账号邀请使用一次性初始化密钥和全新数据库。
- 新增 `tests/specialty_proxy.py`，为 `request_limits.py` 提供同一容器源地址的两个端口，分别转发至基础 Core 和第二个 Core，同时保持 Cookie 主机一致。
- 限流用例固定 `WORKSPACE_LOGIN_FORWARDED_FOR=192.0.2.10`，两个 Core 都信任代理地址，并关闭通用登录重试以保留预期 429 断言。
- 每个用例前清理 `request_rate_limits`；所有业务 fixture 使用随机 UUID；结束时删除临时容器、Compose 卷、网络和测试环境文件。
- `REVIEW_REMINDER_AGE_SECONDS` 接入 Compose 环境变量，专项设置为 0，默认仍为 300。
- `test.ps1 -Docker` 已调用新的专项入口，GitHub Actions 保持单条主命令。

## 修改文件

- `deploy/docker-compose.yml`
- `scripts/test.ps1`
- `scripts/test-specialty.ps1`
- `tests/e2e.py`
- `tests/request_limits.py`
- `tests/specialty_proxy.py`
- `docs/TASK_BOARD.md`
- `docs/runbook/A13-testing.md`
- `docs/handoffs/CI-20261206-specialty-regression.md`

## 契约变更

- 无。REST、Proto、SSE、错误码和数据库迁移均未变化。

## 验证命令与结果

```text
./scripts/test-specialty.ps1 -Docker
specialty event notification guard: PASS
specialty web account invitations: PASS
specialty room roles: PASS
specialty room chat: PASS
specialty document review: PASS
specialty room plugins: PASS
specialty room agent tools: PASS
specialty request limits: PASS
specialty login proxy direct: PASS
specialty login proxy trusted: PASS
All specialty Docker checks passed.
```

```text
PowerShell Parser: scripts/test.ps1 PASS; scripts/test-specialty.ps1 PASS
python -m py_compile tests/e2e.py tests/request_limits.py tests/specialty_proxy.py: PASS
git diff --check: PASS
```

本地 `./scripts/test.ps1 -Docker` 已通过 contract、Go test/vet、前端状态和连接池阶段；重建 Worker 镜像时外部 Docker Hub 认证连接超时，未完成本地全量。GitHub Actions run `47648899500` 在 head `d476c79` 上完整通过（7m47s），日志确认九项专项均执行且 `All specialty Docker checks passed.`。

## 验收映射

- 九项专项测试进入主回归：通过。
- GitHub Actions 单条主命令覆盖：代码已接入，等待最终 CI。
- 独立数据库、项目与网络隔离：通过。
- Worker 停止、单 active Run 与限流状态清理：通过。
- 临时资源清理：通过，未残留 specialty 容器、卷或网络。
- 直连忽略转发头、可信代理按转发 IP 共享额度：通过。

## 发现的问题与修复

- `py_compile` 向只读仓库挂载写入 `__pycache__`：设置 `PYTHONPYCACHEPREFIX=/tmp/pycache`。
- 代理下双 Core 的登录 IP 归属不稳定：新增固定源地址 TCP 代理和可信代理配置，限流专项固定 XFF。
- `core-b` 环境复制误删 `TRUSTED_LOGIN_PROXIES`：仅在可信代理专核显式替换，普通第二 Core 保留基础配置。
- 通用登录重试吞掉限流断言的 429：限流专项显式设置 `WORKSPACE_E2E_WAIT_LOGIN_QUOTA=0`。
- 限流自然分钟余量过短：`request_limits.py` 从 15 秒提高到 45 秒。
- `docker run` 继承镜像 Compose 标签导致主 Core 匹配到两个容器：主容器查询限定 `container-number=1`。
- GitHub CI 47647945380 发现 runner 的 uild/ 被 Docker root 写入后，专项临时 env 文件无法创建：已改为系统临时目录，并重新通过本地专项。

## 已知问题与风险

- `grpcio-tools` 仍由临时 Python 容器在线安装；已启用 `--no-cache-dir`、重试和超时，CI 仍依赖包索引可用性。
- GitHub CI `47738684800` 已通过；当前仅等待合并窗口。

## 需要其他 Agent 处理的事项

- 无；COORD 已完成合并审查，建议 fast-forward。

## 下一任务建议

- 后续可将 grpcio-tools 固化到专用测试镜像，减少外部包索引抖动。
