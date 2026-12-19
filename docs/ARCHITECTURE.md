# FeatherHUD 技术方案与架构评审

> v2.3 · 2026-12-13 · Windows x64 · **V1.0 原生网络监控已实现，尚未通过完整发布验收**
>
> V1.0 新增普通权限的单网卡速度与累计流量，详见 [网络设计与实测](NETWORK.md)。已验证本机以太网和 VPN，Wi-Fi 实机及物理休眠恢复仍待验证。
>
> 本文保留技术研究、选型条件和性能预算。常规 HUD 使用普通权限、进程内 PresentData、DXCore/WDDM 和 DirectWrite。0.4 经单独授权在开发机安装官方 PawnIO 2.2.0 受限版，温度由用户主动启动的最小助手读取。参见 [温度设计及实测](CPU_TEMPERATURE.md)、[实现记录](IMPLEMENTATION.md) 和 [使用说明](../README.md)。

## 1. 评审结论与待决事项

保留 C++、Win32、小面积透明文字、事件驱动和按需采集。**先决定要测什么，再用与该指标同义的最小采集路径。** 在相同数据质量下，先看游戏呈现、整机功耗和系统总开销，最后才用实现复杂度打破平局。任何安全或真实性问题都不能用更低的 CPU 数字抵消。

| 原方案的关键问题 | 建议决定 | 验证或否决条件 |
| --- | --- | --- |
| App FPS 混入提交频率，500 ms 刷新被当作实时性 | 拆成显示、应用、提交三种口径，默认显示帧率。单列事件到达延迟和样本年龄 | 无可靠显示事件时标缺失，仅在允许时显式改为提交口径。见 §3 |
| A/B/C 平行待选，忽略 ETW 预留内存 | 优先验证 B 的进程内 PresentData，A 测已有服务共享和冷启动，C 仅作参考工具 | 三者做同口径对照。B 不能通过权限、丢失、能耗或维护门槛时重新选型 |
| 把 PawnIO 当作低风险只读方案 | 基础版不安装内核驱动，不提权。CPU 温度保留为有明确来源的条件 P0 | 需访问特权硬件的分支独立评审。缺失时仍可使用其他指标。见 §4 |
| 先加载三家 SDK | 先试 Windows 自带 DXCore 和 WDDM。确需厂商语义、系统路径缺失或测得更优时，只选相应设备的一条路径 | 系统主传感器、厂商核心、引擎忙碌度各自标注，禁止静默互换。见 §5 |
| CPU 绘制容易掩盖游戏路径变化 | 先测一个静止窗口的影响，再测变化的文字。DirectWrite 灰度位图为质量基线 | 同屏静态窗口已破坏呈现时，优先移到副屏或按应用隐藏。见 §6 |
| 以主进程和平均帧率判断轻量程度 | 保留原预算，增加 ETW 缓冲、DWM、唤醒、温度查询导致的独显驻留和尾延迟对照 | 同时报告绝对量、增量和不确定性。见 §7–8 |
| 以仓库名判断许可 | 精确到提交、单个文件、运行库及安装包。ADLX 的版本标签与后续 MIT 提交必须分开 | 未核清的组件不进入分发包。见 §9 |

**证据边界**　“文档”指官方规定或公开接口，“源码”指指定版本中实际实现，“推导”仅指由参数计算的量，“待测”指必须在目标机器上验证的假设，“不支持”指当前产品边界或信息不足时不能作出的承诺。下文为架构依据，版本索引见 §9。单机试跑仅证明实现记录列明的能力，最快实现、跨平台时延、完整资源和节电幅度均待测。

首版按下列四项的低权限默认值实施。涉及新增特权、驱动、跨产品分发或变更验收标准时仍需单独评审。

1. 是否接受普通权限基础版以及 ETW 无权、CPU 无可信温度时的明确缺项。若每台机器必须有 Package 温度，当前安全边界下无法承诺。
2. 是否接受明确区分 `显示 FPS`、`应用 FPS`、`提交 FPS`，以及标明口径的 `GPU 主温度`、`最忙引擎`。后两项不能代替指定的 Core 或厂商利用率通过验收。
3. 是否批准后续只做 §11 的低权限验证，允许在隔离测试构建里比较 ETW 缓冲参数。任何高权限辅助进程、内核组件和再分发仍须另审。
4. 是否接受 Windows 10 22H2 x64 为候选下限、Windows 11 为主要验证平台，以及 §8 新提出的时效和统计判据。缺设备时相应格子留作“未测试”。

## 2. 产品范围与最小架构

默认白色文字、透明背景、横向单行，标签常规、数值半粗。以下只展示布局，数值为示例。

```text
显示 FPS 144 | GPU 72% 64°C | CPU 18% 52°C
```

| 优先级 | 范围 |
| --- | --- |
| P0 | 目标进程显示帧率、可选应用帧率、明确标注的提交帧率。CPU 全机使用率和条件可用的 Package/Die 温度。GPU 温度、使用率及设备选择。整机物理内存使用率。有效来源依设备和权限决定 |
| P0 | 单网卡实时下载、上传和累计收发量，支持自动选择及按接口 GUID 指定。四项独立控制 |
| P0 | 透明置顶、穿透、编辑定位、屏幕与 DPI 适配、字体大小、颜色、文字与背景透明度、指标开关和位置记忆。托盘、设置、单实例、隐藏、暂停、恢复、退出、本地配置 |
| P1 | 同口径帧时间、1% Low，CPU 频率与功耗，GPU 热点、频率、显存、功耗、电压、风扇。纵排、描边、阴影、字重、排序、快捷键、显示器预设、用户主动启用的开机启动 |
| P2 | 可溯源的渲染或显示延迟等。无专门端到端测量时不提供输入到光子的延迟 |

面向 Intel/AMD CPU，NVIDIA/AMD/Intel 独显、集显和混合显卡。优先桌面、普通窗口及无边框全屏。默认离线，无账号、遥测、自动更新、HTTP 服务、录屏、云历史或周期日志。暂不覆盖 ARM64、macOS、Linux。严禁注入、图形 Hook、读取游戏内存、截图估帧、规避反作弊、调压、超频和风扇控制。

```text
普通权限 FeatherHUD.exe
  UI 消息循环 ── 前台/会话/显示/托盘事件 ──→ 采集控制与目标代次
       ↑                                      │
       │                              按到期时间合并低频工作
       │                                      ├── 系统时间与选定 GPU
       │                                      ├── IP Helper 单网卡计数，与使用率共享 1 秒周期
       │                                      └── 帧事件批量出队、按链聚合 ← ProcessTrace 线程（仅 B）
       └── 最多一条更新通知 ← 最新快照 ←────────┘
  文本或样式改变 → 小位图 → 分层窗口。仅位置改变 → 移动窗口。
```

先用 UI 线程和一个采集线程，B 工作时再加阻塞式 ETW 消费线程。只在硬件调用确实阻塞出队且不能规避时拆分。A、B、C 是互斥实验路径，产品只保留胜出路径及经证明必要的兼容路径。暂不引入插件总线、数据库、常驻服务、独立渲染线程或通用无锁框架。

每个指标保存设备身份、语义、单位、来源及版本、可选值、采样区间、采集 QPC、源时间戳及可用性。帧快照另含 PID、进程创建时间、会话代次、SwapChain、口径、窗口长度、样本数、最后有效事件时间和丢失标志。源时钟未校准时单独记录读取时间，不把它当成硬件测量时刻。

- 状态区分有效、预热、未支持、拒绝访问、设备休眠、数据过期、事件不完整、错误。有效的 0% 应保留。无效值显示 `--`，设置页给出来源和原因。缺项允许隐藏。
- 硬件数据建议超过两个采样周期标为过期，显式错误、切卡、目标更换或恢复时立即失效。HUD 比较格式化后的文字、状态、单位和样式，不因时间戳变化重复绘制。
- 有效性按指标管理。同一设备的功率不可读不应使温度下线。选择、变更和降级均可在设置页解释，避免把不同数据源拼成一条连续曲线。

## 3. FPS 与 PresentMon

### 3.1 先定指标，再选采集路径

依据 [v2.6.1 指标表][pm-metrics]、[PresentEvent 结构][pm-event]、[上游逐帧计算][pm-calc] 和 [Console 列定义][pm-cli]。以下是产品统计规则提案，须用相同事件流对齐上游，不能将自算值标成 SDK 原值。

| HUD 口径 | 数据与处理 | 不能据此推断 |
| --- | --- | --- |
| 显示 FPS，默认 | 对应 `PM_METRIC_DISPLAYED_FPS`。B 只处理最终确认为 Presented 且有有效 `Displayed` 记录的帧，遍历各次显示的 QPC，排除重复显示、无效和未显示帧。可辨认的新生成帧纳入 | 无法证明每个像素被人眼看见，不能据此断言 VRR 开启或获得面板扫描次数 |
| 应用 FPS，可选 | 对应 `PM_METRIC_APPLICATION_FPS`。反映应用渲染并显示的新帧。B 需核对上游应用帧索引归属和帧类型，证据充分时才报告，排除重复和生成帧 | 不等同于 Present 调用率。缺少标记时无法保证区分原生帧与生成帧 |
| 提交 FPS，可选降级 | 对应 `PM_METRIC_PRESENTED_FPS` 的提交口径。以目标链可辨认的运行时 Present 起点去重计时，包含成功提交后被丢弃的帧。测试调用、失败和缺失起点单独统计，核对上游差异 | 不能称为显示或应用 FPS。Runtime 为 Other 时，不把内核推断的时间冒充 API 调用时间 |

**源码发现**　一个 Present 可能对应零次或多次显示。关闭 `mTrackDisplay` 后，分析器可在运行时结束处直接标记 Presented，无法据此推出已上屏。[提前完成分支][pm-early] 及 [CSV 转换][pm-csvtype] 还说明，默认 CSV 字符串可能把 NotSet、Repeated 都输出为 Application。不得按 CSV 行数计帧，也不得以该标签单独验证插帧。显示时长 `DisplayedTime`、相邻显示时间差和时间戳有不同含义。

**统计提案**　以事件时间排序，按同一进程代次、链和口径，取以最新已确认事件为终点的 1 s 滑窗。保留窗口左侧最近的一个连续前驱，以完整间隔计算 `FPS = (n − 1) × QPC频率 / (末时间 − 首时间)`，n 为参与计算的时间点数。报告实际跨度。至少两个有效时间点，时间逆序无法修复、间隔非正、预热不足或跨越坏窗口均显示缺失。按 500 ms 发布，避免单纯数半秒内事件再乘二。无新事件时不推进虚假时间戳，建议 2 s 过期清窗，极低帧率可能显示缺失。对延迟批次以源 QPC 合并，错过已封口窗口计入迟到率。A 的动态查询窗口、偏移、统计函数及返回链必须另行对齐。

- 多链以近 2 s 有效新显示事件数为初选，候选连续两个窗口明显领先再切换。接近、多窗口歧义、链重建或地址复用时重新预热，允许手动选链。不要累加链。以实际被测窗口和诊断记录核对，不能保证自动识别主链。
- 对局内插帧场景额外启用帧类型追踪，核查具体驱动、游戏和生成技术。缺少证据时只报告可观测口径，在设置页注明“生成帧覆盖未知”。无法分清重复与新帧且会影响结果时停报该口径。仅用户允许时显示 `提交 FPS`，重置统计窗口。
- P1 帧时间取相应事件间隔。建议 1% Low 使用 60 s 内至少 100 个有效间隔，选最慢 `ceil(0.01 × N)` 个，取 `1000 / 平均毫秒数`，仅末端舍入。丢失和切换时重置，另报 p99、p99.9。此定义与百分位帧率不能混称。

**口径自检示例（仅用于评审）。** 在同一完整区间内，应用成功提交 100 帧，其中 10 帧被丢弃，另有 30 个可确认的生成帧上屏，重复扫描 5 次。预期提交数 100、应用显示数 90、显示新帧数 120。重复扫描不加计。若去掉帧类型信息，应能撤下无法证实的应用帧率。此例检查计数，速率仍按上述事件间隔计算。

### 3.2 三条路径的实际工作量

固定 [PresentMon v2.6.1][pm-ver]。只构建 [PresentData 或 Console][pm-build] 无需整套 Capture UI。采集接口与 SDK 不是同一层。

| 路径 | 文档和源码确认 | 实验与去留 |
| --- | --- | --- |
| **B 进程内 PresentData，主候选** | [Console 主线程][pm-main] 直接配置 `PMTraceConsumer`、`PMTraceSession`，可按 PID 过滤。保留 ETW 消费和关联计算，省去子进程、服务协议、CSV 格式化与解析 | B0 保持上游缓冲和延迟策略。B1 仅改变缓冲参数。B2 另测关闭显示追踪的提交模式。B2 不参加显示 FPS 性能排名 |
| **A 官方 SDK + Service，共享候选** | [服务端][pm-svc] 在无目标时可关 provider、重置消费者并保留会话。该版本初始化时未开消费者 PID 过滤，打开显示、GPU、输入、帧类型、应用时序、着色器编译等。低频查询不等于低频 ETW。[遥测线程][pm-tel] 在有客户端时初始化，按设备指标需求进入轮询 | A0 仅查帧率，A1 复用已有遥测且关闭重复厂商采集。分开测服务原本未运行、已空闲、已有活跃客户端的全量成本和新增成本。无新增提权且共享确有收益时可胜出 |
| **C 官方 Console + 管道，诊断候选** | 该版本可独立运行，直接开 ETW。[输出循环][pm-out] 有 100 ms 休眠，[CSV 输出][pm-csv] 对 stdout 刷新。每帧文本、进程调度、管道阻塞和解析均需计费 | 仅验证目标、字段及离线回放，保留为诊断基线。阻塞或语义不足直接淘汰。不能将 C 的开销外推到 B |

A 使用[服务配套 DLL][pm-sdk]，避免随包覆盖 `PresentMonAPI2.dll`。按 [API 头文件][pm-api] 开会话、检查指标能力、跟踪 PID、注册动态查询、轮询所有返回链，停用时释放查询、停止跟踪、关会话。先试 1 s 窗口、500 ms 轮询，核对链地址和数据年龄，缺少必要时间戳时用 Frame Query 做对照。无可靠新鲜度或丢失检测则不能宣称等价。禁止为本客户端更改共享服务全局刷新策略，断连后使旧句柄失效。服务启动的[同名冲突分支][pm-svc]可能先停止已有同名会话，测试前核查冲突，B/C 不复用其会话名。

C 参考参数为 `--process_id <PID> --session_name FeatherHUD.ConsoleTest --output_stdout --no_console_stats --no_track_input --no_track_gpu --terminate_on_proc_exit`。保留显示追踪和丢帧记录，另测 `--track_frame_type`。只在提交组加 `--no_track_display`，同时关 GPU 和输入。[参数约束][pm-args] 会使不兼容开关失效。并行排空 stdout/stderr，按版本和列名解析，检查表头、退出码、丢失警告及管道背压，禁止停止同名外部会话。

### 3.3 B 的最小配置和真正的内存成本

1. **保留必要事件。** [会话源码][pm-providers] 有事件 ID、关键字及按功能启用的分支。显示组开 `mTrackDisplay`，关 `mTrackGPU`、视频、输入、外部测量、应用时序、混合复制分析、PC 延迟、着色器编译和非必要进程初始枚举。帧类型按 §3.1 单独比较。核对实际 provider 清单，部分进程及驱动事件仍会启用。关闭 GPU 工作时长追踪不影响另行读取的 GPU 传感器。
2. **过滤层级。** 设置 `mFilteredProcessIds` 并注册 PID。上游[消费者仍接受 DWM][pm-filter]，DxgKrnl、DWM、Win32k 的跨进程关联是显示归因的一部分。不要给所有 provider 强加 PID 过滤，也不能把进程内集成当成仅本进程的私有 ETW 会话。
3. **从默认值做对照。** [StartTrace 前的配置][pm-buffer] 为 64 KiB × 256 至 1024，名义缓冲池约 **16–64 MiB**。这是请求量推导，非实测常驻。实时会话未设 `FlushTimer` 时默认约 1 s，缓冲满也会提前交付。[ETW 规则][etw-props] 规定当前模式至少每逻辑处理器两个缓冲，系统可调整实际值。故 500 ms UI 节拍不能保证 500 ms 数据年龄。
4. **只改一个变量。** B1 仍用 64 KiB，试 `MinimumBuffers=0` 让 ETW 调整下限，初测保持原上限。以 16 个逻辑处理器为例，规则下限为 32 个，约 2 MiB，不能当成实测节省。测得高峰后才试降低上限并留突发余量。记录返回的实际缓冲大小、数量、空闲、使用峰值和丢失。若无收益或出现丢失，恢复 B0。缓冲数是源码常量，需要小补丁及升级回归。
5. **时效与唤醒。** 先不强制 flush。若低事件率下超时，仅对自有会话试 500/250 ms 合并刷新，测事件到达 p95/p99、CPU、唤醒和焦耳。不得每帧刷新。保持上游 [2 s 缺事件延后上限][pm-main] 作基线，该上限仅针对待补齐记录，不是固定显示延迟。
6. **批量消费。** [ProcessTrace][process-trace] 在专用线程阻塞。采集线程先试每 500 ms 批量取走进程和帧事件，复用向量、及时释放帧引用。上游默认环长 2048，峰值需覆盖“目标 + DWM + 突发 + 最长出队停顿”。独立对照 100/250 ms 批取与[等待就绪事件][pm-ready]，不要把每次就绪都映射成 UI 唤醒。就绪句柄属于内部结构，升级需检查。上游仍有 [shared_ptr、映射表和锁][pm-event]，不承诺零分配。
7. **故障与停止。** 读取 [QueryEtwStatus][pm-status] 和环溢出计数，分清 ETW 丢失、分析器 IsLost、正常呈现丢弃和本地溢出。丢失增量污染自上次干净检查以来的区间，清窗并重新预热。停止时先禁止旧代次发布，再从控制侧停止自有会话、关闭跟踪、等待消费返回、清空尾批，最后销毁对象。异常退出可能残留系统会话，重启仅诊断，无法确认所有权时不碰它。

### 3.4 目标、安全与替代

- [前台事件][foreground] 用 `EVENT_SYSTEM_FOREGROUND` 和 `WINEVENT_OUTOFCONTEXT`，UI 消息循环接收，启动时读一次当前窗口。过滤自身、Shell 和设置界面。对短暂切换合并处理。允许锁定进程，应对启动器、宿主和子进程。使用有限查询权限核验创建时间，能取得同步句柄时等待退出。无法验证身份时停止归因。
- [StartTrace 权限][etw-start] 与 [PresentMon 限制][pm-readme] 要求核实管理员或 Performance Log Users 身份和 provider ACL。最小权限用户未必能开实时会话，部分进程信息可能缺失。不得自动加组、提升整个 HUD、申请调试权限或退出他人的会话。拒绝时允许使用已获准且兼容的 A，否则 FPS 缺失。B 使用固定且可辨认的专属会话名，避免随机名累积孤儿会话。会话重名、资源耗尽与无权限单独提示。
- 快速切换先清窗，切换进程过滤并校验进程代次和事件时间，防止迟到事件串入。无有效目标不创建会话。前台普通应用无帧时建议试探 5 s 后停止，由前台变化、手动锁定或托盘重试唤回。代价是同一窗口稍后才开始渲染时可能漏掉启动，须测漏检并提供明确重试入口。手动锁定的有效目标保留到退出或暂停。
- [DwmGetCompositionTimingInfo][dwm-time] 在 Windows 8.1 起要求空 HWND，不能给出任意目标窗口的真实 FPS。[GetFrameStatistics][swap-stat] 需要目标交换链对象且有模式限制。只数 DXGI 事件不能通用于所有 API 或推导显示帧。拒绝用桌面刷新率、游戏上限或厂商全局 FPS 猜目标值。

## 4. CPU 使用率与温度的安全边界

### 4.1 无特权基础路径

- 0.3 已接入整机物理内存使用率。调用 [GlobalMemoryStatusEx](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-globalmemorystatusex)，以同一份 [MEMORYSTATUSEX](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/ns-sysinfoapi-memorystatusex) 中的总量和可用量计算百分比。跟随 1 秒使用率调度，单独启用时同样生效。调用失败、总量为零、可用量大于总量或 2 秒没有新样本时显示缺失。
- 0.2 已接入可选 HWiNFO 共享内存，只读第一个 CPU 的明确温度，依赖外部程序的合法授权、传感器刷新和共享开关。共享内存的名称与签名字段无法证明进程身份，仅用于显示。

- [GetSystemTimes][systime] 返回累计时间，Kernel 含 Idle。用 64 位差值，`总量 = ΔKernel + ΔUser`，`忙碌率 = 100 × (总量 − ΔIdle) / 总量`。首读、计数回退、分母非正、空闲超过总量、休眠恢复均重新建基线。这是时间占用率，与按频率归一的处理器效用不同。
- 超过 64 个逻辑处理器时接口只覆盖调用线程的主处理器组。检测多组后，待验证按组采样或 PDH 全机时间计数器，未验证时不显示全机数值。不为每个核创建线程。
- [Win32_TemperatureProbe][wmi-temp] 当前不填实时 CurrentReading。[ACPI 热区][thermal] 描述平台热管理区域，不保证传感器在 CPU 封装。用户态 C++ 不能直接用 [__readmsr][readmsr] 读取特权寄存器。给普通进程管理员令牌也不能改变指令的执行级别。
- 若已有经过授权、提供明确传感器 ID、单位和时间戳的只读数据源，可由原生 C++ 按其契约读取。先核验来源、设备和新鲜度，算入其后台成本。没有此类来源则显示 `CPU 温度 --`，不启动外部监控套件补数。

### 4.2 可选温度路径的真实能力

| 候选 | 已核事实 | 评审处置 |
| --- | --- | --- |
| 已有 PresentMon 服务 | [v2.6.1 的 UCI 实现][pm-uci] 读取核心温度，CPU_TEMPERATURE 是可用核心的平均，缺值路径含 0 回退 | 只能另标“核心均温”，还须证明能力和有效性。不能作为 Package/Die。不要为此安装服务 |
| AMD Ryzen Master Monitoring SDK | [AMD 3.1.1.5478][ryzen] 列出 Ryzen、Threadripper、Windows 10/11 x64，提供监测功能 | AMD 机型的厂商对照候选。驱动、后台进程、传感器语义与二次分发未核准。安装包大小无法代表运行占用 |
| PawnIO + PawnIOLib + 签名模块 | [驱动 INF][pio-inf] 限定 17763 起的目标段，设备 ACL 只列 SY、BA，[对应 SYSTEM 和内置管理员组][sddl]。[正式版加载路径][pio-vm] 检查模块签名 | 已安装也不代表普通用户可打开设备。基础版不携带、不安装、不修改 ACL。拒绝非受限版与未签名模块 |
| LibreHardwareMonitor | [Intel][lhm-i] 和 [AMD][lhm-a] 源码展示具体设备和传感器处理，库有托管代码及外部组件 | 作为对照和错误分析依据。不开整套扫描、不直接引入 .NET、不复制未知授权代码。禁用旧 WinRing0 路线 |

**原文最重要的安全修正**　[模块 0.2.12 的 IntelMSR][pio-i] 和 [AMDFamily17][pio-a] 都含可写接口。AMD 的 `ioctl_read_smn` 还要求调用方协调 PCI 互斥，并在读取前写入索引。这与修改电压或风扇配置用途不同，但确实产生硬件写事务。签名能约束模块来源，无法把整个驱动或模块变成只读。若评审要求硬件层绝对零写，排除该 AMD 路径。若要求内核接口本身无写能力，这两个现成模块都不合格。

### 4.3 已获本机验证许可的原生 C++ 方案

0.4 默认选择 PawnIO。普通权限 HUD 不持有驱动句柄，启动也不弹 UAC。托盘授权后启动单独的 FeatherSensors。HWiNFO 为手动选择的扩展源，不做自动回退。下列为评审基线。本次按明确授权在开发机验证，未做隔离环境和多平台验收。CPU 型号白名单、信任边界、实际版本与后续要求见 [CPU_TEMPERATURE.md](CPU_TEMPERATURE.md)。

1. **预检**　只在隔离测试机验证，核对具体 CPU family/model/stepping、封装与处理器组拓扑、厂商手册、实际设备 ACL、驱动签名、已审核模块哈希及版本组合。保持内存完整性、Secure Boot、Defender 与[易受攻击驱动程序阻止列表][blocklist]原状态。受阻则结束该路径。
2. **边界**　若必须提权，首选用户明确启动、随本次会话结束的最小采集助手，重新评审后才可实现。HUD 始终普通权限。助手自身决定允许的传感器和固定采样周期，只输出带来源、时戳、代次和状态的温度。限定本地会话与调用者身份、拒绝远程连接，不接受路径、模块字节、寄存器地址、命令或任意频率，不传出驱动句柄。无需此功能时不部署助手。
3. **接口**　按 [PawnIOLib 的 C ABI][pio-lib] 由 RAII 管理受信 DLL、模块及句柄，按版本检查、打开、加载固定模块、执行指定读操作、关闭的顺序管理，检查 HRESULT、返回长度和有效字段。驱动安装、库加载、模块签名和传感器支持是四项独立检查。只信任受限安装路径，防止用户可写文件进入高权限进程。
4. **Intel**　依据 [Intel SDM][sdm] 对目标型号核对 Package 热管理能力和寄存器定义。选择该封装可用逻辑处理器，作用域内设置并恢复组亲和性。核实目标温度、Package 热状态的有效位及温差后，按该型号定义用目标温度减温差。[LHM 的 TjMax 回退][lhm-tj] 在读取失败时可能采用 100°C，FeatherHUD 禁止照搬。核心最大值、平均值、到 TjMax 距离不能当 Package。
5. **AMD**　仅对已核对处理器文档、范围位、偏移及跨工具互斥协议的型号试验。一次获取目标读数，互斥超时或状态异常直接跳过，不扫 PCI、SMU 和所有 CCD。[k10temp 说明][amd-temp] 和 LHM 源码均区分控制温度 Tctl、芯片温度 Tdie。未证实偏移与相等关系时只能原名显示或缺失，不能统一减常数。
6. **对照与退出**　空闲、阶跃负载、热稳态、冷却、睡眠恢复分别采样。记录传感器身份、分辨率、采样时差和误差，按型号预先确定容差。共享同一底层驱动的工具只能证明解析一致。遇到异常值、模块不匹配、权限丢失、锁争用或客户退出立即失效，释放资源，不卸载用户已有驱动。

## 5. GPU 路径与数据语义

### 5.1 先做一次跨厂商最小验证

先由 DXGI 或 DXCore 确认设备。运行期使用适配器 LUID、物理适配器索引与设备代次，跨重启重新匹配稳定硬件标识。用 PCI 域/总线/设备/功能、厂商 ID、设备和子系统 ID 交叉核验，重名卡和混合显卡不得按序号或名称猜测。输出所在适配器可能与渲染适配器不同。默认单卡直接选择，多卡优先记住用户选择，有可靠进程级引擎活动证据才自动关联。切换清空计数基线。

| 路径 | 读取办法 | 语义与验收 |
| --- | --- | --- |
| W0，DXCore | [枚举定义][dx-state] 与 [QueryState][dx-query] 支持按物理适配器查询 `AdapterTemperatureCelsius`，按物理卡和引擎查询 `AdapterEngineRunningTimeMicroseconds`。逐状态调用 `IsQueryStateSupported`，比对[公开头文件][dx-h]和实际 SDK 声明、输入输出类型和实际 HRESULT | 温度标“GPU 温度”，不自称 Core。按引擎算 `100 × Δ运行微秒 / Δ实际微秒`。仅在采样范围完整时取最大值并标“最忙引擎”。引擎不可相加。与[任务管理器的聚合思路][taskgpu]一致，不保证数值相等 |
| W1，WDDM 备选 | 按 LUID 打开适配器，调用 [D3DKMTQueryAdapterInfo][kmt-query] 查询 `KMTQAITYPE_ADAPTERPERFDATA`，指定物理索引，及时关闭句柄。[SDK 头文件][kmt-header] 将该类型置于 WDDM 2.4 条件下 | [Temperature][kmt-temp] 为主传感器的 0.1°C 单位，除以 10。Power 单位为 0.1%，禁止显示成 W。PowerStateOverride 不能证明本次调用未唤醒独显 |
| W2，PDH 仅作使用率备选 | W0 无法给出完整引擎时才试 GPU Engine 计数器，复用查询，按[本地化通配符规则][pdh]展开，处理动态进程实例和双样本预热 | 按物理卡和引擎分组、核对实例是否为进程分片，避免重复加总。实例多、名称不稳或归属无法证明时放弃，不做高频全系统扫描 |

[System Informer 实际实现][si-gpu] 用 WDDM 查询并除以 10，还提到无传感器的卡可能返回零。只参考单卡转换逻辑，不能照搬其跨卡取最大值。零温且无有效性依据时记为未确定，确证的零负载仍有效。DXCore 的基础版本下限不能证明所有新增查询可用，找不到符号时跳过。**W0/W1 是少依赖候选，尚未证明耗电更低。**

### 5.2 厂商路径按需择一

| 厂商 | 原生 C++ 方案 | 实际限制与对照 |
| --- | --- | --- |
| NVIDIA | 消费级优先比测 [NVAPI R620][nv-h]。枚举物理卡，检查结构版本、返回状态、传感器数量与 GPU target，用 `NvAPI_GPU_GetThermalSettings` 读核心，用 `NvAPI_GPU_GetDynamicPstatesInfoEx` 读 GPU 域且要求 bIsPresent。对照 [PresentMon NVAPI 实现][pm-nv] | 若需 NVML，使用 `nvmlInit_v2`、按 PCI ID 匹配、缓存句柄、结束时 Shutdown。优先 `nvmlDeviceGetTemperatureV`，旧符号已弃用，限明确支持的兼容路径。`nvmlDeviceGetUtilizationRates` 返回的 `gpu` 字段 指采样窗内执行内核的时间比例，窗随产品变化。消费级只获[有限支持][nv-doc]，取句柄也可能初始化 GPU。见[查询文档][nv-query]及[头文件][nvml-h] |
| AMD | [ADLX 2.0.0.125][ad-ver] 使用 `IADLXPerformanceMonitoringServices`，缓存每卡支持信息，分别检查 GPUUsage、GPUTemperature、GPUHotspotTemperature。按[官方 C++ 示例][ad-sample]读取并释放指标对象 | [接口说明][ad-h] 明示 GetCurrentGPUMetrics 单次调用需时，连续采集推荐历史。对照 1 Hz 单次读与满足目标周期的最小历史缓冲跟踪，成对 Start/Stop，比较后台唤醒、延迟、历史时间戳和内存。旧驱动[可降级][ad-compat]。ADL 仅在明确需要旧卡时重审 |
| Intel | [IGCL 头文件][ig-h]，按版本初始化，遥测通常需 `CTL_INIT_FLAG_USE_LEVEL_ZERO`。优先验证一次 `ctlPowerTelemetryGet` 得到温度、时间和全局活动，逐项检查 bSupported、类型和单位。对照 [PresentMon IGCL][pm-ig] | `gpuCurrentTemperature` 为报告最高值的芯片传感器，标“GPU 最高温”。同一时基下 `100 × ΔglobalActivityCounter / ΔtimeStamp` 表示任意引擎忙碌时间比例。也可按[官方示例][ig-sample]枚举温度类型及引擎，`ctlEngineGetActivity` 需两次差分。不能将单引擎当全局，不把核显温度称作 CPU Package |

### 5.3 控制成本与失效

- 先确认用户要看哪块卡和哪种指标，再加载相关模块。厂商全局、最忙引擎和目标进程负载分别建模。相同设备同一调用能产出多项时只读一次，禁止同时常驻多套 SDK 做“校准”。P1 将芯片功率、板卡功率、能量差分、功率百分比及各时钟域分开命名。
- 笔记本和多卡默认不主动探测未选独显。设备枚举、DLL 初始化、首次获取句柄、首次读取、持续采集、释放后的回睡分别测。没有无唤醒证据时，只在用户选择或确认活跃时采集，并提供完全关闭选项。绝不为了判断是否休眠而持续轮询可能唤醒设备的 API。
- 仅从 [System32 或受信厂商安装位置][dll] 安全加载，校验位数、来源、依赖搜索路径、接口版本和必需符号。禁止搜索工作目录或 PATH 中的同名 DLL。句柄丢失、驱动升级、热插拔或计数回退时丢弃该代次，释放后再枚举。无支持与拒绝访问不定时重试，瞬态故障建议 1/4/16 s 各试一次，失败后等用户操作或设备变化。
- 对照同卡、同时间窗、同物理量，记录误差和缺失率。厂商 UI 平滑曲线、WDDM 主温、Hotspot、CPU 封装及最忙引擎之间不存在通用换算。若某一路只提供替代指标，兼容性表须单列。

## 6. 透明窗口、呈现路径和文字渲染

### 6.1 窗口存在本身就可能改变结果

[微软 Flip Model 文档][flip] 明确说明，其他桌面内容出现在游戏之上时，DWM 可能回到合成、执行反向合成，或借助多平面叠加（MPO）维持 Independent Flip。静止 HUD 不再绘字时仍占据桌面区域。单看 HUD 进程的 GPU 百分比不能判定影响。

- **文档确认**　[窗口化 DXGI 的 VRR 路径][vrr] 涉及游戏交换链的 tearing 能力、创建和 Present 标志及同步间隔。HUD 无法替游戏设置这些条件。`AllowsTearing=1`、刷新率、MPO 能力位和单个 PresentMode 都不能单独证明 VRR 已生效。
- **待测**　在 VRR 范围中段锁帧、范围边界和不限帧下对照，固定 HAGS、系统窗口化游戏优化、垂直同步、分辨率和驱动配置。记录 [PresentMode][pm-mode] 按帧占比、按时长占比及切换次数，区分 Hardware: Independent Flip、Hardware Composed: Independent Flip、Composed: Flip 和 Legacy Flip。以 [GPUView][gpuview] 复核合成和排队。能读取显示器实时刷新 OSD 或外部仪器时交叉验证，缺少证据写“VRR 状态未确认”。
- **边界**　置顶层不能保证覆盖真正独占全屏、受保护内容和安全桌面。HDR 下的 SDR 文字亮度、跨屏混合刷新率、屏幕缩放、其他覆盖层争用平面都要单测。遇到可复现帧时间恶化、闪烁或 VRR 冲突，优先换副屏或按应用隐藏，提供一键暂停。不关闭 MPO、不改游戏配置、不通过注入补救。

### 6.2 窗口行为

采用小型顶层 `WS_POPUP`，配合 `WS_EX_LAYERED`、`WS_EX_TRANSPARENT`、`WS_EX_NOACTIVATE`、`WS_EX_TOOLWINDOW`，置顶时加 `SWP_NOACTIVATE`。依据[分层窗口规则][layer]，透明样式使鼠标继续到下层。编辑时临时撤销穿透，增加可命中的半透明拖动区，完成或取消后恢复。验证跨进程鼠标、滚轮、触控、焦点、任务栏、Alt+Tab，不靠单一命中测试返回值。

通过清单启用 [Per-Monitor V2][dpi]，处理 `WM_DPICHANGED` 建议矩形、显示变化、负坐标和拔屏。按显示器身份、相对锚点和 DIP 偏移持久化，失联移回可见边界。只移动时优先 SetWindowPos。正常测量期间固定所需宽度，预留数字宽度，避免文本抖动和反复调整窗口尺寸。禁止全屏透明位图和持续置顶计时器。

### 6.3 以同一提交方式比较渲染开销

统一终点为最小 32 位预乘 BGRA 位图，`ULW_ALPHA`、`AC_SRC_ALPHA`，整体不透明度与文字、背景的独立透明度只应用一次。以覆盖率乘文字 alpha，再按预乘 source-over 混合。透明像素 RGB 为 0，逐通道不大于 alpha。[预乘规则][blend]。不与 SetLayeredWindowAttributes 混用，否则要重置 layered 样式才能恢复 ULW。

| 路径 | 实现与参考 | 必须单独计量的工作 |
| --- | --- | --- |
| R1，DirectWrite 灰度 CPU 基线 | [微软示例][dw-sample] 通过 GDI Interop 建内存目标，[自定义渲染器][dw-glyph] 转发 DrawGlyphRun。用 `IDWriteBitmapRenderTarget1` 显式设[灰度抗锯齿][dw-aa]，清为透明，布局经文本渲染器画入内存 DC。[官方透明示例][dw-render] 的最终合成需适配 ULW | 工厂、字体与首字形开销，布局和光栅化、透明清除。先验证能否从目标 DC 直接提交和 alpha 正确性，需转换时计入整次拷贝。普通示例的 BitBlt 不证明透明效果合格 |
| R2，GDI 掩码 | 缓存字体、内存 DC 和 DIB，以灰度抗锯齿在黑底画白字。[GDI 操作可能清掉高字节][gdi-alpha]，读取 [DIB 前同步][dib]，从灰度覆盖率生成彩色预乘像素 | GDI 批次同步、掩码遍历、第二块表面、多字重布局、回退字体和缩放质量。禁止把未定义 alpha 直接当透明文本 |
| R3，Direct2D 软件目标 | 复用 DWrite 布局，比较 [WIC 位图目标][wic] 或绑定内存 DC 的软件目标，预乘格式、灰度文本，按需 BeginDraw/EndDraw | 设备资源、画刷、结束绘制与锁定或复制成本。需处理目标失效。遵循[资源复用建议][d2d]，分开计算冷启动和常驻 |
| R4，条件研究 | 只有测出 ULW 提交是瓶颈才试 [UpdateLayeredWindowIndirect 的 prcDirty][dirty]。只有实测表明需要另一条合成路径才评估 D2D/D3D + DirectComposition | 脏矩形只限制源更新范围，不能推断 DWM 成本同比下降。硬件路径需连同 GPU 驻留、交换链、提交和设备丢失恢复一起测 |

**可计算的下限与未知项。** [UpdateLayeredWindow][ulw] 更新整窗。假设物理尺寸 640×32，单份像素为 80 KiB，2 次/s 对应 160 KiB/s 的逻辑像素量。200% DPI 两边翻倍后为 320 KiB/份。3840×2160 全屏则约 31.6 MiB/份。以上仅为面积乘 4，不能换算成真实带宽、CPU 时间、显存或功耗。当前未找到与本项目字重、尺寸、透明度和更新率一致的可移植实测，没有依据给三种 API 排绝对名次。

**减量先于换 API。** 先比较最终显示字符串，未变直接跳过。缓存字体、格式、静态标签、DPI 和最大尺寸位图。只在文字变化时重建必要的动态布局，不缓存每个历史字符串。固定字号和数字宽度先测整行重排，只有分析证明热点才拆数字段或缓存字形。默认不引入字形图集、后台动画或每帧呈现循环。

**渲染验证。** 对 100/150/200% DPI、10/16/48 DIP、单行长短文本、不同字重、白黑和彩色背景、透明及半透明、缺字回退做像素与目视检查。单测静止、相同值重复输入、每 500 ms 改数字及仅移动四组。分别测冷启动首画、稳定期每次布局、栅格、混合、提交的耗时和分配，另测 DWM 与 GPU。离屏重复迭代只用于分离微小开销，正式能耗测试按真实 0–2 Hz，不把 ULW 调用返回当作显示完成。

## 7. 线程、事件、功耗与交互

### 7.1 默认调度

| 工作 | 默认频率 | 限制 |
| --- | --- | --- |
| UI | GetMessage 阻塞，非交互合并发布最多 2 次/s | 未变时 0 次重绘，拖动及设置预览按输入驱动 |
| FPS | 仅有效目标开启，事件连续处理，默认每 500 ms 聚合 | 关闭 FPS 则取消其截止时间并解绑目标，完全停用时停止自有 ETW |
| CPU/GPU 使用率 | 1000 ms | 首次差分无值，使用实际经过时间。同一查询结果共享 |
| 网络 | 1000 ms | 复用使用率截止时间和现有 Worker。每周期只查选中接口，四项全关时撤销通知并停止采集 |
| 温度 | 2000 ms | 若与使用率来自同一次查询，不再额外唤醒设备 |
| P1 频率、功耗、电压和风扇 | 前三项 1–2 s，风扇 3 s | 未勾选且无依赖时不初始化 |
| 隐藏、暂停、锁屏、休眠、显示器关闭 | 只等恢复、设置和退出事件 | 无采样截止时间、无自有绘制和会话。共享服务只释放本客户端资源 |

- **计时。** 用一个可取消的单次 [SetWaitableTimerEx][timer]，以 QPC 截止时间安排最近到期工作，控制、目标退出和停止事件一并等待。低频采样先试 50 ms 容差，对齐 500/1000/2000 ms 边界，关闭 FPS 时按剩余任务重算。过期任务只做最新一次，跳过积压，恢复后重建基线。无工作时无限等待。禁止忙等、每毫秒轮询、默认高分辨率定时器和 [timeBeginPeriod][resolution]。
- **优先级。** UI 与 ETW 先用正常优先级。上游 [Console 消费线程][pm-pri] 和[服务消费线程][pm-svc-pri] 会请求 TIME_CRITICAL，B 不照搬。记录游戏抢占、DPC、丢失和上下文切换。只对独立的非时效硬件工作比较 [EcoQoS][eco] 与默认调度，不把 UI、帧事件消费或整个进程降速，不长期绑定核心。
- **数据交接。** 采集线程单写最新快照，短锁下覆盖并检查“通知待处理”位，仅首次置位投递一次消息。UI 同锁取副本并清位，绘制和 SDK 调用都在锁外。投递失败允许重试，窗口销毁后不投递。仅在性能证据表明有竞争时改变同步结构。
- **分配。** 自有热路径使用定长字段、可复用字符和批次缓冲、按链有界时间环，设置最大目标、链、记录和批量上限。初始只跟一个目标，最多保留 8 条候选链，超限标歧义。容量按峰值实测，溢出有计数且污染窗口作废，禁止截断后仍报正常。P1 未开时不保留 60 s 历史。分别跟踪我方、PresentData、格式化、COM 和驱动内部分配。
- **阻塞。** 同一卡串行。用调用耗时及最后完成时间识别超时，UI 依据一次性到期通知自行撤下失效数据。取消等待不能打断任意同步驱动调用，不能强杀线程或在调用尚未返回时卸载 DLL。若有可复现的阻塞，先禁用问题路径。只有确实需要该功能时再评审隔离进程和额外预算。
- **生命周期。** 用 [WTS 会话通知][wts]、[电源变更通知][power] 和显示事件驱动。暂停优先于自动恢复，睡眠前释放自有会话和可能维持独显活跃的句柄，恢复仅重建用户仍开启的来源。全透明、无选中指标或按应用隐藏时等同隐藏，用户主动暂停不会因解锁自行取消。退出先停止发布和新采样，异步等待工作结束，再释放对象、托盘及窗口。

### 7.2 交互与配置

默认主屏顶部居中、距上缘 16 DIP、Segoe UI 16 DIP、白色 100% 文字、黑色 0% 背景。字号 10–48 DIP，指标以竖线分组。设置对话框按需创建，关闭后释放。使用 Shell_NotifyIcon 并处理 TaskbarCreated，用户会话内单实例，快捷键需要时才注册。预览只响应编辑事件。

配置建议存于 `%LOCALAPPDATA%\FeatherHUD\settings.json`，取代原暂名。保留 UTF-8 JSON、schemaVersion、overlay、metrics、sampling、fps、startup，增加目标口径、降级授权和 GPU 选择。只在启动与提交时解析，先选系统可用解析能力或已有合规依赖，不手写通用解析器。校验长度、类型、枚举、周期、位置和颜色，限制文件大小，损坏时给出恢复默认选项。同目录临时文件写完再安全替换，拖动结束或确认时才保存。默认不开机自启。配置只保存用户偏好，严禁以配置文件指定特权模块、脚本路径或硬件操作。

### 7.3 单网卡网络采集

[network.cpp](../src/network.cpp) 使用系统 IP Helper。开启后通过 `GetIfTable2`、`GetIpInterfaceTable` 构建网卡缓存，自动模式检查 IPv4 和 IPv6 默认路由，优先选择有默认路由的物理网卡。手动模式保存接口 GUID。只对一个 LUID 调用 `GetIfEntry2`，校验 GUID，以 QPC 实际间隔计算 64 位计数增量。速度与累计值使用同一快照。每次只展示一个统计层，避免 VPN、虚拟交换机与底层物理网卡重复计量。

IP 接口和默认路由变化回调只标记缓存失效。采样线程在下一次到期时重新选择。断线、切换、回退、时间异常及休眠恢复使差分基线失效。无新增自建线程、周期定时器、WMI 轮询、网络请求或驱动依赖。控制面板、托盘和 HUD 共用同一快照。具体选卡规则、计量范围、复测步骤与开销见 [NETWORK.md](NETWORK.md)。

## 8. 可复现实验与验收

### 8.1 沿用 v1.0 预算

数值是工程目标，全部**未实测**。报告基线、总量、差值和不确定性，不得因缺项、缩短测量或更改分母而宣称通过。

| 指标 | 目标 | 统计口径 |
| --- | --- | --- |
| 桌面常驻 CPU | ≤ 0.1% | 主程序和必要用户态组件 CPU 时间之和 ÷ 墙钟时间 ÷ 整机逻辑处理器数，另报 CPU ms/s |
| 游戏中软件 CPU | ≤ 0.5% | 同一分母，完整 P0。另列 System、DWM、ISR/DPC 的增量 |
| 工作集 | 主进程尽量 ≤ 15 MB，全套用户态尽量 ≤ 30 MB | 沿用十进制 MB，设置关闭后报稳定值和峰值，同时报私有工作集、私有提交及共享页重复计数。ETW 缓冲、内核池、显存独立列示，不简单相加 |
| 游戏平均 FPS 损失 | ≤ 1% | 同游戏配对，`100 × (基线 − 开启) / 基线`。限帧场景另看超时帧、功耗和延迟 |
| 1% Low、尾帧时间 | 无可重复明显恶化 | 同时列 p50/p95/p99/p99.9、尖峰次数、分布和呈现模式 |
| EXE 体积 | 尽量 ≤ 5 MB | Release x64 不含符号，另报完整安装体积、运行库、SDK 和驱动 |
| I/O 与联网 | 稳态无周期写入，默认零请求 | 统计所有必要组件，外部安装、显式保存和诊断分列 |
| 稳定性 | 72 h | 无可复现崩溃、采集卡死、会话泄漏及持续内存、线程、GDI/USER 或句柄增长 |
| GPU、DWM、整机功耗 | 尽可能接近基线 | 功率、固定时段能量、空闲唤醒、独显驻留和回睡、呈现路径均须报告，未给出统一瓦数阈值 |

**建议增加、待评审的真实性门槛。** 固定 ETL 回放中，同链同区间的可判定事件计数和分类逐项对账，排除边界要列原因。稳定实时测试要求 ETW 丢失和内部溢出增量均为 0，分析器未决与 IsLost 单报。稳态连续出帧（≥ 30 FPS）先以 HUD 发布时最后有效事件的年龄 p95 ≤ 1.5 s 作为试验线，另报 p99、首个有效值时间及超过 2 s 的缺失比例。不能靠丢弃旧样本改善该统计。降级构建须有单独结果，不冒充完整 P0。

### 8.2 用消融实验定位开销

| 组 | 进程及采集 | 窗口 | 主要比较 |
| --- | --- | --- | --- |
| A | 全关，保留同一外部测量条件 | 无 | 原机基线。共享服务本来就有时加测原始常驻基线 |
| B | 程序运行，全部暂停 | 隐藏 | B−A 测空载进程、托盘与是否仍有周期工作 |
| C0 | 全部采集关闭 | 单次提交后静止 | C0−B 测窗口存在本身，尤其 Independent Flip、MPO、VRR |
| C1 | 全部采集关闭 | 同尺寸 2 Hz 变字，R1/R2/R3 分跑 | C1−C0 测动态更新，分开移动副屏和同屏 |
| D | 硬件采集，CPU、温度、单个 GPU 路径再分测 | 隐藏 | D−B 测初始化、每次采样、独显唤醒与停止后驻留 |
| E | 只开 FPS，同一目标，A/B/C 路径分跑 | 隐藏 | E−B 测会话、消费者、分析、输出、IPC 成本 |
| F0 / F1 | 完整 P0 | F0 无窗口，F1 同屏显示 | F1−F0 测真实 HUD 增量，F1−A 测总影响。检查模块间非线性叠加 |

D、E、F0 为隔离测量的诊断开关，正常隐藏必须停采。C 组用明确标为测试的固定文本序列，禁止进入产品指标。FPS 的“路径 A/B/C”和本表“组 A–F”分栏记录。

### 8.3 测量协议和选型规则

1. **固定环境。** Release x64，记录硬件、固件、Windows build、驱动、工具版本、代码与补丁哈希、采样配置、屏幕拓扑、刷新率、DPI、HDR、VRR、HAGS、VSync、帧率上限、游戏模式、供电和电源计划。固定场景、亮度、热稳态和后台任务。首启、暖启、稳态、停止回睡分别测。
2. **两类实验分开。** 同一脱敏 ETL 分别回放，按相同目标、链、时间边界对齐未舍入的帧记录，验证算法和标签。回放无法评估实时 provider、缓冲、唤醒或功耗。实时对照不得同时启动多个候选收集器。上游工具与 B 共享分析逻辑，能查差异但不能独立证明实际上屏。
3. **控制观测扰动。** 性能轮优先用固定 benchmark、引擎原始帧日志、外置功率计或外部采集。另起诊断轮用相同 [WPR/WPA][wpr] 配置与 GPUView 分析热栈、线程、CPU、GPU、DWM 和路径。独立 PresentMon 也会开启 ETW，若发生 provider 复用、已有服务活跃、缓冲冲突或诊断本身唤醒显卡，分组重跑并列出干扰。未测量的 GPU 不通过轮询软件证明其正在休眠。
4. **配对与噪声。** 桌面预热后每状态至少 5 分钟。游戏固定路线或内置 benchmark，每状态至少 5 次，随机或 ABBA 交错次序，先做 A/A 估计噪声。报告每轮原值、配对差、中位数、范围和置信区间方法。以完整轮次而非单帧作为独立样本。建议平均损失的 95% 区间上界 ≤ 1% 才判通过，下界 > 1% 判失败，跨界增样或记不确定。帧时间与能耗须超出 A/A 波动且可重现才判有差异。
5. **能耗。** 插电用同一外置表测固定时段平均 W 和积分 Wh，笔记本另测电池放电长窗口，标记仪表分辨率、充电状态及温度漂移。报告 CPU idle/C-state（可得时）、上下文切换与唤醒次数/s、独显活跃时间和回睡时延。零 GPU 利用率不能推出设备已断电。桌面、锁帧、CPU 瓶颈、GPU 瓶颈分别比较。
6. **归因与选择。** 先淘汰越权、语义错误、未通过许可、掉事件或卡死路径，再比较预算、对游戏和功耗的影响，再看总 CPU、内存和响应。差异低于噪声时取依赖少、维护简单者。若增加服务才能达标或最优结果牺牲原 P0 指标，返回评审。只提交每种已验证场景的结论，禁止宣称一个方案全平台最低。

每轮至少保留环境清单、运行次序、原始时间与计数、缺失区间、统计方法、差异表、模式时间线、异常与去留理由。诊断仅由测试人员主动开启，限制 ETL 保留和访问，去掉无关进程路径及个人信息。72 h 长测用低频资源快照查斜率，短时重采样定位泄漏，不连续写满三天详细 ETL。

## 9. 依赖版本、许可证和分发

以下为**候选来源及工程处理**，不是二进制授权结论。外部软件“用户已有”“构建时引用”“随包再分发”分别审核。闭源驱动实际行为、安装器内容及签名不能靠头文件证明。

| 组件与固定基线 | 已核许可、系统条件 | 交付要求 |
| --- | --- | --- |
| [PresentMon v2.6.1][pm-ver]，`95d0312ab564d89f4b98278a3501ba347259f6cb` | [MIT][pm-lic]。Intel 列 [Windows 10/11][pm-os]。本文不承诺更早系统。源码兼容宏不能代替产品下限 | B 随附版权及许可全文，保留涉及 Intel、NVIDIA 的文件声明，核查传递依赖。A 优先用户已有配套安装，C 仅诊断。不能把整个服务安装包视作单一 MIT 文件 |
| Windows、MSVC、SDK、CMake | 验证基线拟用 VS 2022 17.14、v143 14.44、[Windows SDK 10.0.26100.9457][sdk]、[CMake 3.31.8][cmake]。目标 10 22H2 build 19045 与 11 x64，Per-Monitor V2 自 1703，DXCore 枚举文档列 build 18936，具体项须探测 | 自有代码 C++20。[上游 Release x64][pm-proj] 使用 stdcpplatest、静态 CRT，且引用 CommonUtilities 头。先按上游单独构建，通过窄边界隔离，统一编译器、CRT、迭代器设置，禁止跨不兼容堆释放。试 /MT，改 /MD 须按 [MSVC REDIST][redist] 清单部署。只用系统字体与系统 DLL，不复制工具链、字体或系统库 |
| [NVAPI R620][nv-repo]，`51e5aae4bc40c3ccd3fb7d4dfd94256e7bfc496e` | [头文件][nv-h]及[指定导入库][nv-lic] MIT，官网列 [Windows 10 起][nv-os] | 保留许可和版权。实现来自已安装驱动，不随包复制 nvapi64.dll。使用公开入口，避免私有 QueryInterface 编号 |
| NVML 备选，R620 文档与 [go-nvml v0.13.5-0 中的 13.5.37 头文件][nvml-h]仅作交叉检查 | 该副本来自 Linux 包，有 NVIDIA 单独声明，要求文档和代码注释保留相应免责声明与美国政府用户告知。Windows 下限依匹配驱动 | 不用 Go 包许可替代头文件许可。正式使用前另锁 Windows SDK 来源与条款，当前不分发头或 nvml.dll，许可未清则只测 NVAPI/系统路径 |
| [ADLX 2.0.0.125][ad-ver]，选 `58f816d5e2d362cdd8ab6962bda0d16d0705d79f` | 此提交[改为 MIT][ad-change]，见[许可证][ad-lic]。官方支持 [Windows 10/11][ad-os]，旧驱动功能另测 | 只从已核提交取必要 SDK 文件，保留通知和全文。amdadlx64.dll 来自驱动。**不要用 v2.0 标签代替此提交** |
| [IGCL][ig-readme]，`1db55c364b15649427a71a05d950ab9c1eaf9a07`，头文件 API 1.1 | [Intel Software License Agreement 10.07.21][ig-lic] 限 Intel 平台，须保留版权与使用条款，禁止背书及对其二进制逆向等。遥测要求 64 位。没有据此核定统一最低 Windows build | 只评估 Intel 设备，核查软件及随附材料的告知、第三方条款和混合平台适用性，尤其 AMD CPU 配 Intel 独显。未澄清前不分发相关实现，保留系统路径 |
| [PawnIO 2.2.0][pio-license]，`5cdf4708` | GPL-2.0-or-later，独立 IOCTL 通信等有特例，**不覆盖通过 Pawn 接口加载的模块**。INF 指向 Windows 10 build 17763 起 | 默认不带驱动或安装器。若另准再分发，核对安装器、签名包和实际驱动对应源码，履行 GPL 文本、版权及对应源码提供要求。安装、升级、卸载另审 |
| [PawnIOLib 2.0.0][lib-license]，`df69a83a`，[模块 0.2.12][mod-release]，`40a95f0c` | 库与本次两模块分别为 LGPL-2.1-or-later，须与已装驱动和正式签名构建逐版验证 | 分开核对 [LGPL §6][lib-lgpl] 的告知、许可副本、库及修改源码、允许为调试修改而逆向和替换或重链接路径。模块强制签名与可替换性须专项核清，动态加载本身不解决这些义务 |
| [LibreHardwareMonitor v0.9.6][lhm-lic]，`3d331e33` | MPL-2.0，第三方部分各自授权。本项目只作研究依据 | 不复制实现。若引入或翻译受保护源码，按 [MPL 文件级要求][mpl] 识别覆盖文件、保留通知并向接收方提供对应源码与取得方式，另查嵌入模块 |
| 其他参考与候选 | System Informer、微软示例、Linux 传感器文档仅供对照。Ryzen Master SDK 和可选 JSON 库未获分发批准 | 不拷贝源码、样例资源和闭源安装包。新增依赖时补齐版本、许可证、最低系统和必要性再评审 |

**ADLX 许可核对记录。** [v2.0 标签的协议][ad-old]（`1ca2dd42`，PDF SHA-256 为 `c62178b9d30f75450088c5238193644b45ab5a23442f70f5a3f6b09b951180a6`）的 §§1–4 含用途、目标代码随产品分发、终端协议和不得强制其材料采用特定自由软件许可等约束。2026-12-09 的后续提交删除该协议并加入 MIT。本轮对两版 `IPerformanceMonitoring.h` 与 `mainPerfGPUMetrics.cpp` 分别算 SHA-256，同名文件逐对相同。此事实只确认所读代码对应，选择 MIT 版本仍须记录实际取材提交。不要推及 AMD 驱动或其他组件。

正式构建前记录物料清单，含精确版本、完整 commit、官方 URL、获取文件 SHA-256、许可证文本、修改清单、构建选项、签名验证、可分发文件、依赖闭包与最低系统。安装和卸载说明区分本工具所有和用户已有的组件。当前审查的源码版本不代表已取得匹配二进制或已完成发布审核。

## 10. 风险清单

| 级别 | 风险与触发信号 | 处置和验证阶段 |
| --- | --- | --- |
| 高 | 普通用户打开 ETW 失败，驱动、模块或 ACL 不符 | 只禁用受影响项。不得降安全设置，验证拒绝路径和退出后资源。阶段 1、2、4 |
| 高 | 高权限助手、可写模块或 DLL 搜索路径扩大权限 | 基础版排除。另审 IPC、文件信任、签名、卸载和权限继承。阶段 4 |
| 高 | 显示、应用、提交口径混淆，生成帧、重复帧或多链误计 | 按链对账，证据不足标缺失，允许锁定。阶段 2 |
| 高 | ETW 内核池、掉事件、数据延迟或竞态使结果失真 | 比较 B0/B1、出队策略和缓冲峰值。坏窗失效，回退默认值。阶段 2、6 |
| 高 | 静态覆盖已改变 Independent Flip、VRR、尾延迟或触发闪烁 | C0 与 F0/F1 单独比较，副屏或按应用禁用。阶段 3 |
| 高 | 查询唤醒独显或阻止回睡 | 分开测枚举、首次查询、持续与停止。不能证明安全则不主动查询。阶段 4、6 |
| 高 | 独占、受保护或反作弊环境不允许覆盖或采集 | 标为不支持，关闭相关模块，不承诺兼容或规避。阶段 2、3 |
| 高 | 许可标签错配、可替换性与签名冲突、驱动不可再分发 | 按 §9 精确核对，删去未通过的依赖，重新测包。阶段 1、7 |
| 中高 | 驱动调用阻塞、设备重置、系统恢复后句柄过期 | 失效代次、限次重试，UI 仍可用。复现卡死的后端不得发布。阶段 4、5、7 |
| 中高 | PID 复用、混合显卡、同型号双卡或 API 缺少显示事件 | 验证身份及映射，歧义时手选或缺失。阶段 2、4 |
| 中 | 缩放、HDR、透明边缘、输入穿透、拔屏或 Explorer 重启 | 像素与交互检查，恢复图标和可见位置。阶段 3、5 |
| 中 | 统计噪声或监测工具本身掩盖成本 | 分开性能轮与诊断轮，配对重跑，保留不确定结论。阶段 6 |

## 11. 详细实施计划

下表保留原计划中的候选文件和验收顺序。首版把阶段 1–5 的基础路径合并到一套可运行工程，实际文件见 [实现记录](IMPLEMENTATION.md)。为方便试用而提前集成，未通过的实验和验收条件继续保留。

| 阶段与前置条件 | 任务及预计文件 | 验收产物与停止条件 |
| --- | --- | --- |
| **0 当前** | 维护本文，回答 §1 四项问题 | 人工选择范围和安全边界前停止 |
| 1 基线，须先批准验证 | `docs/DEPENDENCIES.md`、`tools/bench/README.md`、`tests/fixtures/`。锁工具链和许可，准备空载、同一时间轴的 ETL、目标身份、参考帧及硬件清单 | 可复现实验卡、A/A 噪声、现有服务及权限清单。无独立测量条件的项目标未测试 |
| 2 FPS，依赖 1 | `tests/poc/fps/{reference,service,present_data,aggregate}.cpp`、`tests/fps_cases/`。先 C 对列和时钟，再 A0/A1、B0/B1，同口径计量，另测 B2。覆盖丢弃、重复、生成、多链、PID 复用、拒绝、重名、暂停、目标消失和高帧突发 | `docs/reviews/fps.md` 附对账、事件延迟分布、丢失、开销和会话回收。选定一条主路径，不能可靠归因的场景不得开启 |
| 3 呈现与渲染，依赖 1 | `tests/poc/hud/{window,dwrite,gdi_mask,d2d}.cpp`。先做 C0，验证静态覆盖、焦点和 VRR，再做 C1 三路径及混合 DPI、HDR、独占和副屏 | `docs/reviews/overlay.md` 附模式时间线、像素、首画与稳态表。静态已冲突的场景先确定隐藏策略 |
| 4 硬件，依赖 1 | `tests/poc/sensors/{system_times,dxcore,wddm}.cpp`、按缺口增加 `nvapi.cpp`、`nvml.cpp`、`adlx.cpp`、`igcl.cpp`。测空闲、渲染、视频、负载变化、回睡及热插拔。温度助手只先写 `docs/reviews/cpu-access.md` | `docs/reviews/sensors.md` 逐项列来源、单位、权限、失败码、对照、调用 p99、独显唤醒。无单独批准不安装或运行特权组件 |
| 5 P0 集成，须批准 2–4 的结论 | `CMakeLists.txt`、`CMakePresets.json`、`src/app/`、`src/core/`、`src/fps/`、`src/sensors/`、`src/overlay/`、`src/settings/`。先做状态机、快照和生命周期，再接胜出后端、设置与托盘 | `tests/unit/`、`tests/integration/` 覆盖计数回退、过期、丢失、消息合并、配置损坏、暂停恢复、异常退出。未选后端不常驻 |
| 6 性能，依赖 5 | `tools/bench/`、`docs/reviews/performance.md`。跑 §8，按热栈逐项调整出队、定时合并、缓存或后端。每次只改一项 | 交原始数据、统计、构建和前后对照。超预算须列原因与取舍并返回评审，不降低目标 |
| 7 稳定性与发布，依赖 6 | `tests/soak/`、`docs/COMPATIBILITY.md`、`THIRD_PARTY_NOTICES`、`README.md`、必要的 `third_party/` 许可与补丁。做 72 h、干净系统安装卸载、离线、签名和版本复核 | 提交源代码、可复现 Release x64、最小运行包、权限及卸载说明、测试结果、已知限制和更新后的本文。未通过项留在风险表 |
| 8 扩展，另行批准 | P1/P2 按真实需求逐项验证 | 每项默认关闭，重跑相关基准和稳定性测试，不挤占 P0 预算 |

**最低覆盖矩阵。** Windows 10 22H2、Windows 11 目标版本分别记录 build。Intel/AMD CPU，NVIDIA/AMD/Intel GPU，至少一台混合显卡笔记本，另列多组 CPU 与同型号双卡。D3D11、D3D12、Vulkan、OpenGL 各选可重复目标。覆盖桌面、窗口、无边框及可用的独占模式，单/多屏混合 DPI、VRR/HDR、锁帧与不限帧。交叉验证普通用户、已有 ETW 权限、驱动缺失、已有服务、锁屏、睡眠、显示器插拔、Explorer 重启、驱动重置和目标退出。缺设备不能由其他型号代签。

**工程约束。** RAII 管理 HANDLE、HDC、HBITMAP、COM、模块与 ETW 会话，明确替回选入 DC 的对象及释放顺序。UI 资源归 UI，SDK 句柄归采集线程，异步通知不持有裸窗口对象。Release 保留安全编译选项。日志按错误码限流、默认不落盘。仅为已有替代实现、故障隔离或测试建立抽象。不引入托管运行时、浏览器壳、全套 PresentMon UI 或用于将来扩展的基础框架。

---

**实施状态**　0.4 在 i5-12400F 上已读到原生封装温度。AMD 仅验证了控制温度解码，尚无实机验证。普通账户 ETW 权限不足，临时提权测试也出现事件丢失，完整六项验收未通过。主板温度和其他扩展暂停。

[pm-metrics]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/metrics.csv#L33-L35
[pm-event]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentMonTraceConsumer.hpp#L218-L409
[pm-calc]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/CommonUtilities/mc/MetricsCalculator.cpp#L94-L228
[pm-cli]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/README-ConsoleApplication.md#csv-columns
[pm-early]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentMonTraceConsumer.cpp#L2813-L2831
[pm-csvtype]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentMon/CsvOutput.cpp#L49-L69
[pm-ver]: https://github.com/GameTechDev/PresentMon/releases/tag/v2.6.1
[pm-build]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/BUILDING.md#install-build-tool-dependencies
[pm-main]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentMon/MainThread.cpp#L307-L392
[pm-svc]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/PresentMonService/RealtimePresentMonSession.cpp#L30-L191
[pm-tel]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/PresentMonService/PMMainThread.cpp#L113-L175
[pm-out]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentMon/OutputThread.cpp#L607-L636
[pm-csv]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentMon/CsvOutput.cpp#L883-L894
[pm-sdk]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/README-Service.md#getting-started
[pm-api]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/PresentMonAPI2/PresentMonAPI.h#L413-L447
[pm-args]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentMon/CommandLine.cpp#L565-L575
[pm-providers]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentMonTraceSession.cpp#L795-L988
[pm-filter]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentMonTraceConsumer.cpp#L3609-L3639
[pm-buffer]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentMonTraceSession.cpp#L489-L502
[etw-props]: https://learn.microsoft.com/en-us/windows/win32/api/evntrace/ns-evntrace-event_trace_properties
[process-trace]: https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-processtrace
[pm-ready]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/PresentMonService/RealtimePresentMonSession.cpp#L539-L555
[pm-status]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentMonTraceSession.cpp#L685-L710
[foreground]: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook
[etw-start]: https://learn.microsoft.com/en-us/windows/win32/api/evntrace/nf-evntrace-starttracew
[pm-readme]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/README.md#L49-L75
[dwm-time]: https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/nf-dwmapi-dwmgetcompositiontiminginfo
[swap-stat]: https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-getframestatistics
[systime]: https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-getsystemtimes
[wmi-temp]: https://learn.microsoft.com/en-us/windows/win32/cimwin32prov/win32-temperatureprobe
[thermal]: https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/acpi-defined-devices
[readmsr]: https://learn.microsoft.com/en-us/cpp/intrinsics/readmsr?view=msvc-170
[pm-uci]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/ControlLib/uci/UciTelemetryProvider.cpp#L254-L259
[ryzen]: https://www.amd.com/en/developer/ryzen-master-monitoring-sdk.html
[pio-inf]: https://github.com/namazso/PawnIO/blob/2.2.0/PawnIO/PawnIO.inf.in
[sddl]: https://learn.microsoft.com/en-us/windows-hardware/drivers/kernel/sddl-for-device-objects
[pio-vm]: https://github.com/namazso/PawnIO/blob/2.2.0/PawnIO/src/vm.cpp#L761-L802
[lhm-i]: https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/IntelCpu.cs#L605-L619
[lhm-a]: https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/Amd17Cpu.cs#L272-L307
[pio-i]: https://github.com/namazso/PawnIO.Modules/blob/0.2.12/IntelMSR.p#L79-L148
[pio-a]: https://github.com/namazso/PawnIO.Modules/blob/0.2.12/AMDFamily17.p#L131-L208
[blocklist]: https://learn.microsoft.com/en-us/windows/security/application-security/application-control/app-control-for-business/design/microsoft-recommended-driver-block-rules
[pio-lib]: https://github.com/namazso/PawnIOLib/blob/2.0.0/PawnIOLib/public/PawnIOLib.h#L30-L73
[sdm]: https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html
[lhm-tj]: https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/IntelCpu.cs#L531-L542
[amd-temp]: https://www.kernel.org/doc/html/latest/hwmon/k10temp.html
[dx-state]: https://learn.microsoft.com/en-us/windows/win32/api/dxcore_interface/ne-dxcore_interface-dxcoreadapterstate
[dx-query]: https://learn.microsoft.com/en-us/windows/win32/dxcore/dxcore_interface/nf-dxcore_interface-idxcoreadapter-querystate
[dx-h]: https://github.com/microsoft/DirectX-Headers/blob/main/include/directx/dxcore_interface.h#L43-L57
[taskgpu]: https://devblogs.microsoft.com/directx/gpus-in-the-task-manager/
[kmt-query]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/nf-d3dkmthk-d3dkmtqueryadapterinfo
[kmt-header]: https://github.com/microsoft/win32metadata/blob/main/generation/WinSDK/RecompiledIdlHeaders/shared/d3dkmthk.h#L2377-L2395
[kmt-temp]: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmthk/ns-d3dkmthk-_d3dkmt_adapter_perfdata
[pdh]: https://learn.microsoft.com/en-us/windows/win32/api/pdh/nf-pdh-pdhaddenglishcounterw
[si-gpu]: https://github.com/winsiderss/systeminformer/blob/993cf6720679aae2422de7bf3d6f7836970c830a/plugins/ExtendedTools/gpumon.c#L994-L1032
[nv-h]: https://github.com/NVIDIA/nvapi/blob/51e5aae4bc40c3ccd3fb7d4dfd94256e7bfc496e/nvapi.h#L5279-L5448
[pm-nv]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/ControlLib/nvapi/NvapiTelemetryProvider.cpp#L296-L368
[nv-doc]: https://docs.nvidia.com/deploy/nvml-api/620/nvml-api-reference.html
[nv-query]: https://docs.nvidia.com/deploy/nvml-api/620/api/group__nvmlDeviceQueries.html
[nvml-h]: https://github.com/NVIDIA/go-nvml/blob/v0.13.5-0/pkg/nvml/nvml.h
[ad-ver]: https://github.com/GPUOpen-LibrariesAndSDKs/ADLX/blob/58f816d5e2d362cdd8ab6962bda0d16d0705d79f/SDK/Include/ADLXVersion.h
[ad-sample]: https://github.com/GPUOpen-LibrariesAndSDKs/ADLX/blob/58f816d5e2d362cdd8ab6962bda0d16d0705d79f/Samples/CPP/PerformanceMonitoring/PerfGPUMetrics/mainPerfGPUMetrics.cpp#L642-L698
[ad-h]: https://github.com/GPUOpen-LibrariesAndSDKs/ADLX/blob/58f816d5e2d362cdd8ab6962bda0d16d0705d79f/SDK/Include/IPerformanceMonitoring.h#L2334-L2362
[ad-compat]: https://gpuopen.com/manuals/adlx/programming-with-adlx/adlx-programming-guide/specifications/compatibility/
[ig-h]: https://github.com/intel/drivers.gpu.control-library/blob/1db55c364b15649427a71a05d950ab9c1eaf9a07/include/igcl_api.h#L6711-L6737
[pm-ig]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/ControlLib/igcl/IgclTelemetryProvider.cpp#L522-L701
[ig-sample]: https://github.com/intel/drivers.gpu.control-library/blob/1db55c364b15649427a71a05d950ab9c1eaf9a07/Samples/Telemetry_Samples/Sample_TelemetryAPP.cpp#L895-L925
[dll]: https://learn.microsoft.com/en-us/windows/win32/api/libloaderapi/nf-libloaderapi-loadlibraryexw
[flip]: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/for-best-performance--use-dxgi-flip-model
[vrr]: https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/variable-refresh-rate-displays
[pm-mode]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/README-ConsoleApplication.md#L135-L146
[gpuview]: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/using-gpuview
[layer]: https://learn.microsoft.com/en-us/windows/win32/winmsg/window-features#layered-windows
[dpi]: https://learn.microsoft.com/en-us/windows/win32/hidpi/dpi-awareness-context
[blend]: https://learn.microsoft.com/en-us/windows/win32/api/wingdi/ns-wingdi-blendfunction
[dw-sample]: https://github.com/microsoft/Windows-classic-samples/blob/434f6002bdf9cf9829406c3ff2b33387982d6168/Samples/Win7Samples/multimedia/DirectWrite/GdiInterop/GdiInterop.cpp#L315-L354
[dw-glyph]: https://github.com/microsoft/Windows-classic-samples/blob/434f6002bdf9cf9829406c3ff2b33387982d6168/Samples/Win7Samples/multimedia/DirectWrite/GdiInterop/GdiTextRenderer.cpp#L65-L103
[dw-aa]: https://learn.microsoft.com/en-us/windows/win32/api/dwrite_1/nf-dwrite_1-idwritebitmaprendertarget1-settextantialiasmode
[dw-render]: https://learn.microsoft.com/en-us/windows/win32/directwrite/rendering-directwrite
[gdi-alpha]: https://devblogs.microsoft.com/oldnewthing/20210915-00/?p=105687
[dib]: https://learn.microsoft.com/en-us/windows/win32/api/wingdi/nf-wingdi-createdibsection
[wic]: https://learn.microsoft.com/en-us/windows/win32/api/d2d1/nf-d2d1-id2d1factory-createwicbitmaprendertarget%28iwicbitmap_constd2d1_render_target_properties__id2d1rendertarget%29
[d2d]: https://learn.microsoft.com/en-us/windows/win32/direct2d/improving-direct2d-performance
[dirty]: https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-updatelayeredwindowinfo
[ulw]: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-updatelayeredwindow
[timer]: https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-setwaitabletimerex
[resolution]: https://learn.microsoft.com/en-us/windows/win32/api/timeapi/nf-timeapi-timebeginperiod
[pm-pri]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentMon/ConsumerThread.cpp#L7-L19
[pm-svc-pri]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/IntelPresentMon/PresentMonService/RealtimePresentMonSession.cpp#L495-L514
[eco]: https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-setthreadinformation
[wts]: https://learn.microsoft.com/en-us/windows/win32/api/wtsapi32/nf-wtsapi32-wtsregistersessionnotification
[power]: https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-registerpowersettingnotification
[wpr]: https://learn.microsoft.com/en-us/windows-hardware/test/wpt/windows-performance-recorder
[pm-lic]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/LICENSE.txt
[pm-os]: https://game.intel.com/us/intel-presentmon/
[sdk]: https://learn.microsoft.com/en-us/windows/apps/windows-sdk/downloads
[cmake]: https://discourse.cmake.org/t/cmake-3-31-8-available-for-download/14236
[pm-proj]: https://github.com/GameTechDev/PresentMon/blob/v2.6.1/PresentData/PresentData.vcxproj#L251-L264
[redist]: https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files?view=msvc-170
[nv-repo]: https://github.com/NVIDIA/nvapi/blob/51e5aae4bc40c3ccd3fb7d4dfd94256e7bfc496e/README.md
[nv-lic]: https://github.com/NVIDIA/nvapi/blob/51e5aae4bc40c3ccd3fb7d4dfd94256e7bfc496e/License.txt
[nv-os]: https://developer.nvidia.com/nvapi
[ad-change]: https://github.com/GPUOpen-LibrariesAndSDKs/ADLX/commit/58f816d5e2d362cdd8ab6962bda0d16d0705d79f
[ad-lic]: https://github.com/GPUOpen-LibrariesAndSDKs/ADLX/blob/58f816d5e2d362cdd8ab6962bda0d16d0705d79f/LICENSE
[ad-os]: https://gpuopen.com/manuals/adlx/programming-with-adlx/adlx-programming-guide/specifications/supported-operating-systems/
[ig-readme]: https://github.com/intel/drivers.gpu.control-library/blob/1db55c364b15649427a71a05d950ab9c1eaf9a07/README.md
[ig-lic]: https://github.com/intel/drivers.gpu.control-library/blob/1db55c364b15649427a71a05d950ab9c1eaf9a07/LICENSE
[pio-license]: https://github.com/namazso/PawnIO/blob/2.2.0/README.md#license
[lib-license]: https://github.com/namazso/PawnIOLib/blob/2.0.0/README.md#license
[mod-release]: https://github.com/namazso/PawnIO.Modules/releases/tag/0.2.12
[lib-lgpl]: https://github.com/namazso/PawnIOLib/blob/2.0.0/COPYING#L271-L304
[lhm-lic]: https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LICENSE
[mpl]: https://www.mozilla.org/en-US/MPL/2.0/FAQ/
[ad-old]: https://github.com/GPUOpen-LibrariesAndSDKs/ADLX/blob/v2.0/ADLX%20SDK%20License%20Agreement.pdf
