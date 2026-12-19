# FeatherHUD V1.0 网络监控

2026-12-13，Windows x64。网络指标表示**所选网卡上经过的流量**，包括该网卡上其他进程的流量。它不代表游戏进程独占的速度、互联网出口带宽或文件下载的有效载荷。

## 计量与显示

| HUD | 计数来源 | 默认显示 |
| --- | --- | --- |
| ↓ | 相邻两次 InOctets 的增量除以实际秒数 | 开 |
| ↑ | 相邻两次 OutOctets 的增量除以实际秒数 | 开 |
| RX | 当前 InOctets | 关 |
| TX | 当前 OutOctets | 关 |

[MIB_IF_ROW2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/ns-netioapi-mib_if_row2) 提供 64 位字节计数。先在无符号整数域检查回退并相减，再转换为浮点数。经过时间取两次成功读取后 QPC 的差除以 QPC 频率。1,000 ms 是目标间隔，调度延迟不会被当作精确的一秒。速度按十进制在 B/s、KB/s、MB/s、GB/s 间切换，累计量可显示到 EB。托盘“采集状态…”保留准确的整数字节数。

累计数由 Windows 维护，包含 HUD 启动前和暂停期间的网卡流量。重置设备或计数器后可减小。切卡后使用新网卡的累计数。没有跨接口拼接、持久化流量账本、按日清零或周期磁盘写入。

## 自动选择与手动锁定

1. [Network](../src/network.cpp) 首次通过 [GetIfTable2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-getiftable2) 获取网卡及 GUID、LUID、别名、链路状态。去除回环和过滤接口。用 [GetIpInterfaceTable](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-getipinterfacetable) 的 IPv4/IPv6 绑定排除没有 IP 绑定的内部端口。取绑定表失败时保留可识别的接口。
2. 自动模式从 [GetIpForwardTable2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-getipforwardtable2) 选取未过期的默认路由。优先级依次为有默认路由的在线物理网卡、其他有默认路由的在线网卡、其他在线物理网卡、在线 PPP 或隧道接口。同级优先选择[路由和接口度量值之和](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/ns-netioapi-mib_ipforward_row2)最低者，相同则按 GUID 固定次序选择。IPv4 和 IPv6 不累加。无法读取路由表时按没有默认路由处理。
3. 用户也可指定 Wi-Fi、以太网或 VPN 接口。配置只保存接口 GUID。若指定目标离线或被重建为其他 GUID，保留原选择并撤下旧读数。该模式不会自动转至其他网卡。使用原 GUID 重连后重新建立基线。
4. 每次只使用一个接口的计数。VPN 封装、分流、Hyper-V 虚拟交换机等环境中，隧道和物理接口的流量范围可能不同。选择物理网卡可查看该链路总量，选择 VPN 可查看隧道统计。系统未公开单独接口的代理无法单独计量。多链路并行时不做全机求和。自动模式是上述策略，不能保证跟踪任一指定应用的实际路由。

## 调度与生命周期

- [Worker](../src/worker.hpp) 复用 CPU、GPU 使用率和 RAM 的 1 秒截止时间与可等待定时器。正常周期仅调用一次 [GetIfEntry2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-getifentry2)，按缓存 LUID 查询并复核 GUID。四项一起开仍只读一次。只读列表通过共享快照传给菜单和控制面板，菜单展开期间保留原映射。
- [NotifyIpInterfaceChange](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-notifyipinterfacechange) 和自动模式下的 [NotifyRouteChange2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-notifyroutechange2) 使用系统通知，回调仅置原子标志，下一周期合并刷新。正常状态每 60 秒兜底刷新。断线、目标缺失、读表失败或通知注册不完整时，约每 5 秒复查。单次查询失败允许当场重新选卡并重试一次。MIB 表用 FreeMibTable 释放。
- 新目标首读可显示累计量，第二次成功读取后才有速度。任一计数器回退、时间倒退、时间相同或间隔超过 3 秒时，两路速度同时重建基线。旧样本超过 2 秒由 UI 撤下。状态由有效零值、缺失、预热、断线和错误区分。
- 隐藏、暂停、锁屏、显示器关闭、挂起或关闭全部网络指标时，Worker 销毁采集器并在回调外调用 [CancelMibChangeNotify2](https://learn.microsoft.com/en-us/windows/win32/api/netioapi/nf-netioapi-cancelmibchangenotify2)。恢复时重新选择和采样。无新增自建线程、管理员权限、驱动、WMI、抓包、DNS 查询或主动网络请求。系统 IP Helper 库无需随包分发。
- [控制面板](../src/settings_window.cpp)和[托盘菜单](../src/main.cpp)均可开关四项并选择网卡。只要有一项开启，控制面板便可查看同一次读取的四个结果。“显示”列决定哪些项目进入 [HUD](../src/overlay.cpp)。配置延续 schemaVersion 1，增加 `download`、`upload`、`received`、`sent` 和 `networkInterface`。旧版本全六项开启时追加两项速度，保留已自定义的子集或全关状态。

## 本机验证

Windows 11 26H2 26300.10248，12 个逻辑处理器，MSVC x64 Release。所有网络测试均使用非管理员令牌。只读取系统已有的自然流量，未主动产生测试流量或调整网络。两组在不同时间执行，不直接比较两组的字节总量。

### 网速对照

[测试程序](../tests/network.cpp) 在每次生产采样之后，另按同一接口索引调用旧版 GetIfEntry，独立记录时间和字节增量。仅测试参考路径使用 DWORD 逐区间模减，适用于本次低速场景。生产路径全程使用 64 位。两个 API 共享 Windows 底层统计，对照可检查选卡、差分和计时，不能替代外部链路测量。

| 采集方式 | 时长 | HUD 接收 / 参考，B | HUD 发送 / 参考，B | 双向增量完全相同 | 采样耗时 p50 / p95 |
| --- | ---: | ---: | ---: | ---: | ---: |
| [自动选择以太网](reviews/network-ethernet.log) | 30.283 s | 166,525 / 166,525 | 317,730 / 317,730 | 30 / 30 | 161 / 406 µs |
| [手动指定 VPN](reviews/network-vpn.log) | 30.291 s | 375,189 / 375,189 | 374,965 / 374,965 | 28 / 30 | 159 / 436 µs |

两轮预热后均没有重新枚举网卡。两组累计增量与对照值一致。VPN 的第 14、15 个区间接收增量分别少 40 B、多 40 B，符合顺序读取的采样边界差异。按每秒速度绝对误差之和除以参考速度之和计算，以太网下载 / 上传约为 0.012% / 0.011%，VPN 约为 0.045% / 0.024%。测试还检查了指定接口身份及缺失 GUID 不回退。

### 增量开销

[开关对照日志](reviews/network-abba.log) 依次执行关、开、开、关。每次新建测试进程，前 6 次更新预热，再记录 30 次更新。基线开启 CPU 使用率和 RAM，实验组另开四个网络指标。复用生产 Worker、DirectWrite 和隐藏的分层窗口绘制，不运行 FPS、GPU 或温度助手。表中数值为两次运行均值。

| 指标 | 网络关闭 | 网络全开 | 平均增量 |
| --- | ---: | ---: | ---: |
| 每 30 秒 CPU 时间 | 7.81 ms | 39.06 ms | 31.25 ms |
| 进程 CPU 占整机逻辑处理器容量 | 0.0022% | 0.0109% | 0.0087 个百分点 |
| 工作集 | 11.24 MiB | 12.21 MiB | 0.97 MiB |
| 私有提交 | 1.86 MiB | 2.15 MiB | 0.29 MiB |
| 更新次数 | 30 | 30 | 0 |
| GDI / USER 对象 | 2 / 2 | 2 / 2 | 0 / 0 |

CPU 时间来自 GetProcessTimes，短测有 15.625 ms 量化现象，进程周期数另见日志。上述增量包含新增文字绘制。未计入可见桌面合成、内核、网卡驱动和整机功耗，不代表完整 HUD 的常驻预算。已完成控制面板开关状态、四行点击区域、网卡选择入口、实际 HUD 启停检查。Wi-Fi 实机传输、拔插、整机睡眠及高吞吐长稳仍待验证。自动化覆盖选卡优先级、时间异常、超过 2⁵³ 的计数、回退、暂停恢复、网络单项和全部关闭。

### 复测

在本项目有本地工具缓存的 x64 开发机运行下列命令。手动接口测试可在 `--verify` 后追加当前连接的接口索引，测试程序会转为 GUID 再采样。

```powershell
.\tools\build.ps1 -LocalTools -BuildName v0.5-net
.\out\v0.5-net\network_tests.exe --verify
foreach ($arm in '--off','--on','--on','--off') {
    .\out\v0.5-net\network_tests.exe $arm
}
```
