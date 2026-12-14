# 0.4 原生 CPU 温度方案与审查

2026-12-12 · Windows x64 本地验证版 · 先验证 i5-12400F

## 1. 现状与设计偏差

0.2–0.3 的 [SM2 读取器](../src/cpu_heat.cpp) 只打开现成的 HWiNFO 共享映射。该方案最初用于避免在尚未批准的情况下安装内核组件，已有数据源时能复用带时间戳的传感器。实现却将条件扩展设成了唯一来源。之前的测试仅证明可以解析测试映射，不能证明本机能够独立取得温度。没有 HWiNFO 进程时映射不存在，原界面只显示缺失。把外部程序的成本排除在外也不满足整机预算。

0.4 根据新的实施要求作出以下变更。

- JSON 新增 `cpuTemperatureSource`，默认 `pawnio`。旧版未记录独立来源选择，迁移时保留 CPU 温度开关，选用原生路径。仅显式设置为 `hwinfo` 才读 SM2，切换立即清值。配置没有指定可执行路径、驱动操作、地址或轮询周期的能力。
- [HUD](../src/main.cpp) 不提权、不自动安装或启动驱动，不调用硬件写接口。托盘选“CPU 温度来源 → 启动 PawnIO 助手…”时，经 UAC 启动同目录的 [FeatherSensors.exe](../src/sensors.cpp)。助手独立于其他监控软件，使用系统已安装的受限驱动。无 .NET、WinRing0、常驻监控套件、主板温度或新传感器扫描。
- [采集线程](../src/worker.hpp) 每 2 秒请求一次。未授权时没有该项定时工作。暂停、隐藏、锁屏时停止请求，助手阻塞等待，保留会话。关闭温度、切到 HWiNFO 或退出时释放。助手同时等待父进程退出，不依赖正常退出消息。单次等待回复最多 120 ms，超时不排队、不沿用旧值。UI 最晚 4 秒撤下原生旧样本。同步内核调用若挂住，超时只能停止等待，不能保证驱动返回或助手立即退出。
- [本地通道](../src/therm_client.cpp) 用随机会话名、同用户 SID 和同一 Windows 会话核对，拒绝远程连接，双方核对管道进程 ID。助手以匿名级别打开单向输出管道，HUD 只发采样和停止事件。24 字节记录包含状态、序号、QPC、毫摄氏度和 CPUID。没有寄存器代理、任意模块入口、网络端口或驱动句柄传递。不同账户提供 UAC 凭据时会拒绝连接。

## 2. 依据与实现

| 检查对象 | 结论与选择 |
| --- | --- |
| [官方发行说明](https://pawnio.eu/) 和 [安装器 2.2.0](https://github.com/namazso/PawnIO.Setup/releases/tag/2.2.0) | 使用 Official，排除 Unrestricted。受限驱动的[签名检查](https://github.com/namazso/PawnIO/blob/2.2.0/PawnIO/src/vm.cpp#L761-L802)和[设备 ACL](https://github.com/namazso/PawnIO/blob/2.2.0/PawnIO/PawnIO.inf.in#L34-L38)分别约束模块和调用者。ACL 仅列 SYSTEM 与管理员组，不放宽设备权限 |
| [PawnIOLib C 接口](https://github.com/namazso/PawnIOLib/blob/2.0.0/PawnIOLib/public/PawnIOLib.h) | 按实际 2.2.0 安装包的头文件复核。DLL 文件版本 2.2.0，库接口报告 0x20000，设备版本 0x20200，分项检查。显式打开、加载、检查 HRESULT 和单个 64 位结果长度、关闭。固定 DLL 绝对路径，依赖查找限定 System32 |
| [IntelMSR](https://github.com/namazso/PawnIO.Modules/blob/0.2.12/IntelMSR.p) 与 [LHM IntelCpu](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/IntelCpu.cs#L605-L619) | [Intel DTS 文档](https://cdrdv2-public.intel.com/655258/655258-011.pdf#page=79)及 [SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html)。检查 CPUID.06H 的 DTS 与 Package Thermal Management，固定在同一逻辑处理器上读取温度目标 0x1A2 的 [23:16] 和封装热状态 0x1B1 的 [22:16]，恢复组亲和性。只在 bit 31 有效时用目标减温差。拒绝无效目标，不照搬 [LHM 的 100°C 回退](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/IntelCpu.cs#L531-L542) |
| [AMDFamily17](https://github.com/namazso/PawnIO.Modules/blob/0.2.12/AMDFamily17.p#L185-L210)、[LHM Amd17Cpu](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/Amd17Cpu.cs#L272-L307) 与 [k10temp](https://www.kernel.org/doc/html/latest/hwmon/k10temp.html) | 在 Global\\Access_PCI 互斥下，只请求 0x59800。取 [31:21] × 0.125°C，按[上游解码](https://github.com/torvalds/linux/blob/master/drivers/hwmon/k10temp.c)在 bit 19 置位或 [17:16] 为 3 时扣除 49°C 范围偏移。只标 Tctl，绝不自动推算 Tdie。互斥最多等待 10 ms，失败或遗弃则跳过。模块内部需要写 SMN 索引，不能承诺硬件层零写 |

[选择与解码](../src/therm_decode.hpp)只允许单封装、单处理器组。Intel Family 6 的 97h、9Ah、B7h、BAh、BFh 进入试验范围。本次仅验证 97h 步进 5。AMD Family 17h Model 71h、Family 19h Model 21h 和 61h 有 Tctl 路径，尚未经过实机验证。其他型号返回不支持。常规环境范围检查会排除零下制冷等特殊场景。传感器参考来自公开规格和源码，未做物理校准。

## 3. 安全、许可与交付

实际代码见 [pawn_sampler.hpp](../src/pawn_sampler.hpp) 和 [构建清单](../cmake/PawnIO.cmake)。开发机获准安装受限版，官方安装器签名有效，发布者 namazso.eu。安装后 Windows 报告 PawnIO 2.2.0.0 以 Manual 启动类型运行，驱动目录签名为 Microsoft Windows Hardware Compatibility Publisher，Windows SDK 的 signtool /kp /c 验证通过。下表为本轮校验的 SHA-256。

| 文件 | SHA-256 |
| --- | --- |
| PawnIO_setup.exe | `1F519A22E47187F70A1379A48CA604981C4FCF694F4E65B734AAA74A9FBA3032` |
| PawnIO.sys | `FCA6E7D58B0CF38DBB913A2B9E532F48629145D395F454B16A9F58E97B8D3940` |
| PawnIOLib.dll | `D71F62627D66983BB9F5B1C269F27BCD8C1B8A46E794377A6330F84C198F4443` |
| IntelMSR.bin | `30A5A302283DE1E080DFEE99E686ECA91D7E53E911095CB91A320FB961F1CE12` |
| AMDFamily17.bin | `DAE74615761B78BDF064DFB3E136252DDCC6FC727D88F14738D0E5800D427A91` |

- 运行时固定已验证驱动文件、库和两份官方签名模块的哈希，并核对设备版本。检查的是磁盘文件和设备报告，不能证明内核本身的完整性。版本或安装位置变化可能使路径停用。禁止选用非受限版、未签名插件、自动调整 ACL 或要求用户关闭内存完整性、阻止列表及其他防护。本机验证不能代表 HVCI 开启的兼容性。
- 官方模块拥有写能力，助手只调用两种读取函数。驱动安装会留在系统中，也可能被其他有权限的软件调用。生产发布前应签署助手和主程序、置于受限安装目录并完成替换与卸载审查。当前为未签名本地构建，用户可写目录存在启动前被替换的风险。仅在可信目录确认 UAC。
- 驱动及安装器不进入分发包。[驱动许可](https://github.com/namazso/PawnIO/blob/2.2.0/README.md#license)与[库许可](https://github.com/namazso/PawnIOLib/blob/2.0.0/README.md#license)分开处理。两份官方 0.2.12 模块作为独立文件随本地包提供，附 LGPL、源文件、头文件和构建步骤。上游签名密钥不提供。正式再分发前需核清签名要求、修改模块可替换性和源码义务。LibreHardwareMonitor 仅作阅读参考，未复制其传感器实现。

## 4. 实施与验证

1. 已完成原方案偏差审查、来源迁移、安装器验证、受限驱动安装及实际版本锁定。
2. 已完成 Intel / AMD 路径、原生助手、独立进程通信和托盘交互。用 `thermal_tests.exe --pawnio` 调用真实助手，以两秒间隔取得 i5-12400F 的 CPUID 0x90675 和 **45、39、39、39°C**。测试完成后助手退出。未运行 HWiNFO。
3. 自动化测试覆盖温度解码边界、型号筛选、过期共享映射、程序配置、来源切换、读数清除、暂停恢复、绘制和帧分类。测试寄存器向量不会进入生产读数。测试程序不打包。
4. 后续优先在真实 AMD 设备交叉验证 Tctl 和范围位，并补充 HVCI、休眠、权限撤销、重装、超时与 72 小时运行检查。主板及其他扩展保持暂停。

## 5. 全开复测与验收边界

**结论：六个开关均开，五项有值，完整 P0 性能验收未通过。** 不得把缺失的 FPS 解释为 0，也不能把未消耗的持续 ETW 处理开销计作优化收益。

环境为 Windows 11 26H2 26300.10248，i5-12400F，6 核 12 线程，RTX 3060 Ti 32.0.16.2147，2560 × 1440、180 Hz。普通账户此前无法启动 ETW。经明确授权，普通权限 [hud_scene](../tests/scene.cpp) 用 D3D11 硬件交换链生成 640 × 128 窗口。独立临时提权的 [FeatherBench](../tests/bench.cpp) 固定该 PID，复用生产 Worker、Overlay、温度助手和其余采集器。统计进程时间，不计场景生成器、其他进程、内核池和 DWM。此程序没有完整托盘生命周期，不等同于最终 HUD。

- 默认显示模式无有效帧。调整消费者和 provider 的启动顺序仍失败，[第二轮预热](reviews/display-warmup.log) 在 5 秒无帧超时前报告 EventsLost 65,351、BuffersLost 0、内部溢出 0。对照 [PresentMon #748](https://github.com/GameTechDev/PresentMon/issues/748) 仅有系统构建和症状相似，不能认定根因。产品保留上游启动路径。
- [提交模式预热](reviews/submit-warmup.log) 仅在测试目标订阅目标 PID 的 DXGI、D3D9 运行时事件。仍有 1,802 个 ETW 丢失事件，5 秒无帧自动停会话。256 个缓冲是停止前的计数。正式计时没有活动 ETW 会话。测试场景执行 55,815 次成功返回的 Present，未作为 HUD 的 FPS 使用。未修改系统跟踪权限。
- 预热 10 秒，计时 300.001 秒。[61 行原始采样](reviews/pawnio-04.csv) 每 5 秒记录一行，`-1` 代表无读数。301 次发布，151 次独立温度更新，六项齐全次数为 0。程序按设计以 10 退出。记录时另有开发构建等后台负载，临近结束另做了 4 次最终助手读取。单轮数据供定位，未做空载差分或归因。更新后的最终助手又独立取得 42、39、39、39°C；5 分钟窗口使用的是增加超时恢复保护前的 0.4 构建。

| 量 | 观察结果 |
| --- | --- |
| CPU 封装温度 | 5 秒采样点范围 39–51°C |
| 其他硬件读数 | CPU 14.45–89.31%，GPU Max 7.10–15.43%，GPU 主温度 40.4–41.8°C，RAM 38.39–39.44% |
| 进程 CPU | 基准 1,453.125 ms，助手在 GetProcessTimes 粒度下增量为 0，不能解释为没有成本。合计 4.84 ms/s，除以 12 个逻辑处理器约占整机 0.04036% |
| 工作集 | 基准 26.23–27.01 MB，助手 5.82–5.94 MB。同一采样点相加 32.05–32.87 MB，含重复共享页，超过 30 MB 期望 |
| 私有提交 | 基准 3.30–3.51 MB，助手 7.69–7.78 MB |
| 未通过或未测 | 真实显示或提交帧率、持续 ETW 成本、游戏帧损失、显卡与 DWM 增量、整机能耗和长稳。本轮不能验证这些预算。后续在有有效帧事件的系统按架构 §8 重新测量 |

另用最终 0.4 主程序跑 [30 秒桌面基线](reviews/desktop-04.log)，没有申请 UAC、没有启动温度助手。可见窗口 684 × 27，GDI 9、USER 10，单实例和正常退出通过。主进程 5.198 CPU ms/s（整机 0.0433%），工作集 17.08–17.14 MB，超过 15 MB 期望。该结果不能与临时基准直接相减。

测试工具保留在工程，不随应用分发。复测时用 `hud_scene.exe` 启动临时提权的提交模式基准。实际 HUD 和助手都不替用户选择其他 FPS 口径。
