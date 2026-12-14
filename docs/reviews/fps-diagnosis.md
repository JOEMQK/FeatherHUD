# FeatherHUD 帧率缺失排查

2026-12-12，Windows 11 26H2 26300.10248，x64。本次只做诊断。生产代码、用户设置、用户组、系统防护与其他应用的跟踪会话保持原状。

## 普通启动的直接原因

在沙箱外以当前用户的中等完整性令牌运行 `out/figma-ui/hud_tests.exe --frames`，返回 `ETW start 5`。该令牌中 Administrators 仅用于拒绝访问检查，未列出 Performance Log Users。独立探针以自身为目标得到以下结果。

| 检查 | 结果 |
| --- | --- |
| OpenProcess、GetProcessTimes | 均成功 |
| 直接调用 StartTraceW，尚未启用图形事件源 | 5（ERROR_ACCESS_DENIED） |
| 项目 Frames::start，应用、显示、提交 | 三者都返回 5 |
| 仅增加独立会话标志，再用同一普通令牌启动 Frames | 三者仍返回 5 |
| Windows Kernel-EventTracing/Admin | FeatherHUD.PresentData 和 FeatherHUD.RawCheck 均有事件 2，状态 0xC0000022 |

[Windows 的启动权限说明](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-starttracew)与实测一致。失败发生在创建实时会话时，早于帧事件处理。[Worker](../../src/worker.hpp#L99) 当前把目标不可访问和 ETW 拒绝访问合并提示。CPU 温度助手不持有 HUD 的帧率会话，也不会改变 HUD 的访问令牌。

## 有权限后仍无数据的原因

复用 [D3D11 测试窗口](../../tests/scene.cpp)，临时提权的基准程序校验窗口进程身份并固定该 PID。先按 PID 订阅 DXGI，直接统计 Present 开始和结束事件，另外发送 16 个独立测试标记检查实时回调。随后使用项目 [Frames](../../src/frames.cpp) 和锁定的 PresentMon 版本 `95d0312ab564d89f4b98278a3501ba347259f6cb` 测试三种模式。未用 Present 调用次数填充 HUD。

原始对照每段约 1.6 秒。下表仅列出使用相同缓冲设置和 QPC 时钟的段落，分段采集边界可能截断事件对。

| 轮次 | ETW 实时会话 | DXGI 开始 / 结束 | 测试标记 | EventsLost |
| --- | --- | ---: | ---: | ---: |
| 1 | 原设置 | 0 / 0 | 16 | 616 |
| 1 | 独立 | 182 / 182 | 16 | 0 |
| 2 | 独立 | 309 / 310 | 16 | 0 |
| 2 | 原设置 | 0 / 0 | 16 | 502 |
| 2 | 独立 | 173 / 173 | 16 | 0 |

测试副本只在 [PresentMonTraceSession.cpp](https://github.com/GameTechDev/PresentMon/blob/95d0312ab564d89f4b98278a3501ba347259f6cb/PresentData/PresentMonTraceSession.cpp#L496) 的 `LogFileMode` 增加 `EVENT_TRACE_INDEPENDENT_SESSION_MODE`。据 [Microsoft 文档](https://learn.microsoft.com/en-us/windows/win32/etw/logging-mode-constants)，该标志可隔离其他会话的事件写入失败。相同图形事件源另有 FrameViewService、RzPresentMon 两个会话，观测期间两者丢失计数都上升。未逐一停用，无法确认发起故障的具体会话。更换时间源、调整缓冲大小的对照未恢复 DXGI 回调。

| 实际采集模式 | 原设置，5 秒累计 ETW 事件丢失 | 独立会话，5.5 秒累计 ETW 事件丢失 | 独立会话有数值的轮询次数 |
| --- | ---: | ---: | ---: |
| 显示 | 31,377 | 0 | 8 / 11 |
| 提交 | 1,945 | 0 | 8 / 11 |
| 应用 | 42,869 | 0 | 0 / 11 |

原设置三种模式均未收到可出队的 Present，5 秒超时后停止。独立会话模式下三组均收到事件，首个非空批次仍触发一次内部异常判定，之后显示与提交均有读数。表中 [EventsLost](https://learn.microsoft.com/en-us/windows/win32/api/evntrace/ns-evntrace-event_trace_properties) 是会话丢失的事件数，不能换算成游戏丢帧数。相邻轮询可能复用同一批数据。两次采集先后进行，未对真实游戏、帧率准确度或性能预算做验收。

原始记录见[原构建](fps-original.log)及[独立会话测试构建](fps-independent.log)。日志里的 `fps=-1.0` 代表无有效值。模式 0、1、2 分别代表显示、应用、提交。

## 当前选择与后续处理

用户配置中 `fps=true`、`fpsMode=1`，即[应用帧率](../../src/hud.hpp#L11)。[设置页](../../src/settings_window.cpp#L62)固定写成“显示帧率”。独立会话下，应用模式的出队批次共包含 570 条记录，测试窗口缺少明确的应用帧类型标记，[过滤逻辑](../../src/frame_filter.hpp#L24)按设计拒绝报告。实际游戏是否提供标记须逐个验证。

1. 普通 HUD 保持现有权限。若要在这台机器上采集，需另行决定 ETW 授权方式，例如经用户同意仅启动随会话退出的 FPS 助手。独立会话标志无法授予权限。
2. 在构建时为锁定的 PresentMon 源码加入独立会话标志，保留缺失检测和原始统计口径。回归测试应覆盖其他图形会话同时运行的场景。
3. 设置页按实际模式显示名称，并区分目标访问失败、ETW 拒绝访问、事件丢失和缺少应用标记。常规游戏可手动选择显示 FPS，不自动改写偏好或以提交帧率代替显示帧率。
