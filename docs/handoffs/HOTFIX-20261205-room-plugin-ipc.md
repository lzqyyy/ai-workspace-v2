# Handoff: HOTFIX-20261205 房间插件 Unix Socket 卷初始化

- 状态：DONE
- 最终合并就绪证据：GitHub Actions [47738684800](https://github.com/lzqyyy/ai-workspace-v2/actions/runs/47738684800) PASS（代码 head `424f0b1`）；见 [V0.3.0 验收记录](../acceptance/V0.3.0-workspace-room-extension.md)。
- 主责 Agent：CORE/QA
- 分支 / 提交：agent/core/m2-h05-gap-version / 424f0b1（修复提交 1a2f79a）
- 开始时间：2026-12-05
- 完成时间：2026-12-06

## 目标

修复 room plugin runner 的 Unix Socket 命名卷不可写问题，并用真实 Compose overlay 回归覆盖 Core 插件发现与调用。

## 根因

`room_plugin_ipc` 卷使用 `nocopy: true`，命名卷首次挂载时不会复制 runner 镜像中预先创建的 `10001:10001 0700` 目录。新卷中的 `/run/room-plugin-ipc` 因而是 `root:root 0755`，UID 10001 的 runner 无法创建 `runner.sock`。

隔离复现结果：

```text
drwxr-xr-x 2 root root 4096 /run/room-plugin-ipc
touch: cannot touch '/run/room-plugin-ipc/runner.sock': Permission denied
```

## 修复方式

- 新增一次性 `room-plugin-ipc-init` 服务，复用 runner 镜像，在 Core 和 runner 启动前执行：
  先 `chmod 0700 /run/room-plugin-ipc`，再 `chown 10001:10001 /run/room-plugin-ipc`，最后校验目录为 `10001:10001 700`；不递归修改卷内容。
- 初始化服务仅在启动阶段以 root 运行，根文件系统只读、无网络、`cap_drop: [ALL]`，只增加完成属主修复所需的 `CHOWN`、`FOWNER`，并启用 `no-new-privileges`。
- Core 与 runner 均通过 `service_completed_successfully` 等待初始化完成。runner 本身仍为 UID 10001、只读根文件系统、无网络、零 capability。
- 保留 `nocopy: true`，避免镜像目录内容与陈旧 Socket 被隐式复制；卷属主改由显式初始化保证。
- 基础 Compose 的宿主机端口改为 `${HTTP_HOST_PORT:-8080}:8080`，默认行为不变，仅用于 overlay 回归时分配随机宿主机端口并隔离并行 Compose project。
- 新增 `scripts/test-room-plugin-deployment.ps1` 并接入 `scripts/test.ps1 -Docker`。脚本实际启动基础 Compose + 房间插件 overlay，校验初始化服务、Core health、runner 稳定性和 Socket，然后复用 `tests/deployment_room_plugin.py` 完成插件发现、成员授权和一次 gRPC 插件调用。`up` 或初始化失败时先输出 Docker 版本、Compose 服务状态、三类容器日志以及 init/runner/Core inspect 信息，再清理现场。

## 修改文件

- `deploy/docker-compose.room-plugins.yml`
- `deploy/docker-compose.yml`
- `scripts/test-room-plugin-deployment.ps1`
- `scripts/test.ps1`
- `tests/validate_contracts.py`
- `docs/TASK_BOARD.md`
- `docs/runbook/A13-testing.md`
- `docs/handoffs/HOTFIX-20261205-room-plugin-ipc.md`

## 契约变更

- 无。REST、Proto、SSE、错误码和数据库迁移均未变化；Core 默认仍发布宿主机 `8080`。

## 验证命令与结果

1. 修复前隔离卷权限复现：

```powershell
docker run --rm --network none --read-only --cap-drop ALL `
  --security-opt no-new-privileges:true --user 10001:10001 `
  --mount "type=volume,src=room-plugin-ipc-prefix-repro,dst=/run/room-plugin-ipc,volume-nocopy=true" `
  --entrypoint sh ai-workspace-v2-room-plugin-runner:pre-fix `
  -c 'touch /run/room-plugin-ipc/runner.sock'
```

结果：失败，`Permission denied`，与已知事实一致。

2. 修复后相同权限边界下先执行初始化，再以 UID 10001 创建 Socket：

```powershell
docker run --rm --network none --read-only --cap-drop ALL `
  --cap-add CHOWN --cap-add FOWNER --security-opt no-new-privileges:true --user 0:0 `
  --mount "type=volume,src=room-plugin-ipc-fix-repro,dst=/run/room-plugin-ipc,volume-nocopy=true" `
  --entrypoint sh ai-workspace-v2-room-plugin-runner:pre-fix `
  -c 'chown -R 10001:10001 /run/room-plugin-ipc && chmod 0700 /run/room-plugin-ipc'
```

随后以 UID 10001 创建 Socket，结果：`volume init socket creation: PASS`。目录为 `10001:10001 0700`。

3. Compose 合并与端口隔离：

```powershell
$env:HTTP_HOST_PORT='0'
docker compose -p ai-workspace-v2-room-plugin-test --env-file .env `
  -f deploy/docker-compose.yml -f deploy/docker-compose.room-plugins.yml config
```

结果：PASS。初始化服务、完成依赖、`CHOWN/FOWNER`、只读 Socket 挂载和随机宿主机端口均出现在解析结果中。

4. 脚本与契约静态检查：

```powershell
[System.Management.Automation.Language.Parser]::ParseFile(...)
python tests/validate_contracts.py
```

结果：PowerShell 解析 PASS；契约校验 PASS。

5. 完整真实 overlay：

```powershell
$env:ROOM_PLUGIN_TEST_HTTPS_PROXY='http://host.docker.internal:7893'
./scripts/test-room-plugin-deployment.ps1
```

结果：本地完整 overlay 未完成。两次有限重试均被外部镜像源网络阻塞：第一次拉取 Core 基础镜像认证超时，第二次 Ubuntu `noble/universe` 索引连接失败。

GitHub Actions run `47541162576` 已成功构建并启动基础栈，但 `room-plugin-ipc-init` 在 Compose 完成依赖处退出 1；旧脚本在 `up` 抛错时直接清理，未留下容器日志。随后完成：

- 回归脚本在 `up`、init、Core 或 runner 失败时先输出 `docker version`、`compose ps -a`、服务日志和完整容器 inspect 状态，再执行 `down -v`。
- init 命令改为不可递归、先 `chmod` 后 `chown`，避免对卷内容做递归属主修改及“先改属主后修改模式”的顺序风险；最终仍强制校验 `10001:10001 700`。
- 本地真实 Compose init 容器已通过：日志为 `0:0 755 -> 10001:10001 700`，退出码 0；Docker label 容器查找成功。
- GitHub Actions run `47632820980` 验证初始化命令修复后，Compose `up` 已不再因 init 退出 1 失败，说明 init 权限命令修复生效。
- 同一 run 随后暴露出回归脚本的容器查找兼容性问题：GitHub Runner 的 Compose `v2.38.2` 对脚本中的 `docker compose ps` 调用返回非零。现已完全改用 Docker 原生 label 过滤（`com.docker.compose.project`、`com.docker.compose.service`）定位容器，不再依赖 Compose `ps` 参数差异；启动、init、Core、runner 和 Socket 校验统一在失败时输出诊断。
- GitHub Actions run `47634217175` 在提交 `1a2f79a` 上全部通过。日志确认 init 容器成功退出、runner/Core 启动，随后输出：

```text
deployment room plugin: PASS
room plugin compose overlay: PASS
All Docker-first checks passed.
```

- 完整 overlay 已实际覆盖基础 Compose、房间插件 overlay、卷初始化、Unix Socket、Core 插件发现、成员授权和一次 gRPC 插件调用。

## 验收映射

- 命名卷属主/初始化语义：通过（隔离回归）。
- runner 可创建 Unix Socket：通过（隔离回归）。
- runner 只读根文件系统、无网络、零 capability：通过（Compose 配置与隔离运行参数保持）。
- Core 发现 Python 插件并完成插件调用：通过（GitHub CI 47634217175）。
- 可重复真实 Compose overlay 回归：通过（`./scripts/test.ps1 -Docker`，GitHub CI 47634217175）。

## 已知问题与风险

- 本地完整 overlay 曾受 Docker Hub/Ubuntu 镜像源网络限制；同一脚本已在 GitHub CI 完整执行并通过。
- 单次 root 初始化容器是明确的特权窗口，但仅持有 `CHOWN/FOWNER`、无网络、根文件系统只读且执行后退出；runner 权限没有放宽。
- CI 构建仍依赖 Docker Hub 与 Ubuntu 软件源可用；本次 run 已通过。

## 需要其他 Agent 处理的事项

- 无；交由 COORD 做最终合并审查。

## 下一任务建议

- 保持该 overlay 回归为发布门禁；CI 已保留 `room plugin compose overlay: PASS` 日志。
