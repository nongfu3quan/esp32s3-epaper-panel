# 板载固件归档与校验记录

`release/` 按版本号（SHA-256 前 8 位）保留多个镜像，不再互相覆盖。最新一版 `GDEY075Z08_Standalone-7eaeb99e.bin` 是板子上正在跑的（2026-12-20 21:58 编译并刷入 app0；面板 SPI 改批量 `writeBytes()` + 10 MHz，开机 Wi‑Fi 与三色全刷并行、SNTP 不再阻塞；相框灰阶驱动 57.56 s → 34.06 s，翻页 push 1,984 → 1,713 ms）。上一版 `GDEY075Z08_Standalone-f1adbcbd.bin` 保留同目录可回滚。

## 版本清单

| 文件 | 大小 (B) | 灰阶方案 | 备注 / 首次入库 |
| --- | --- | --- | --- |
| `GDEY075Z08_Standalone-7eaeb99e.bin` | 1,793,744 | 86 级 = 85 轮 × 1 帧，VDH 0x3F（满幅） | 2026-12-20 晚，当前板载运行；面板 SPI 批量发送 + 10 MHz，开机联网并行、SNTP 非阻塞 |
| `GDEY075Z08_Standalone-f1adbcbd.bin` | 1,792,912 | 86 级 = 85 轮 × 1 帧，VDH 0x3F（满幅） | 2026-12-19 凌晨，SD 时钟改到 50 MHz（硬件实际 40 MHz），其余与 b55a6925 相同，7eaeb99e 前的上一版 |
| `GDEY075Z08_Standalone-b55a6925.bin` | 1,792,912 | 86 级 = 85 轮 × 1 帧，VDH 0x3F（满幅） | 2026-12-18 晚，修复版（串口保护/字体重试/BTC 解析/行情回退等），f1adbcbd 前的上一版 |
| `GDEY075Z08_Standalone-973593ab.bin` | 1,784,144 | 86 级 = 85 轮 × 1 帧，VDH 0x3F（满幅） | 2026-12-18 晚，六页版式（黄历并入日历），b55a6925 前的上一版 |
| `GDEY075Z08_Standalone-b9aa93e6.bin` | 1,782,400 | 86 级 = 85 轮 × 1 帧，VDH 0x3F（满幅） | 2026-12-17 白天，七页版式，`nlv=85` |
| `GDEY075Z08_Standalone-679d3af8.bin` | 1,782,048 | 74 级 = 73 轮 × 1 帧，VDH 0x2F（弱脉冲） | 2026-12-17 凌晨，`nlv=73`（中间调偏红，被 b9aa93e6 取代） |
| `GDEY075Z08_Standalone-8866880c.bin` | 1,781,024 | 38 级 = 37 轮 × 1 帧，VDH 0x3F | 2026-12-16，`nlv=37`（提交 92b1b39） |
| `GDEY075Z08_Standalone-4bf1c210.bin` | 1,781,952 | 20 档 + `IMG_PAPER_MATCH` | 2026-12-15（提交 6f15cf5），旧接口无 `nlv` 字段 |
| `GDEY075Z08_Standalone-9cc4b6a1.bin` | 1,781,840 | 20 档 | 2026-12-15（提交 2032199），旧接口无 `nlv` 字段 |

各镜像的写入位置都是 `0x10000`（app0）：`esptool write-flash -z 0x10000 <bin>`。

## 2026-12-20 晚 · 7eaeb99e（面板 SPI 批量传输 + 10 MHz，开机联网并行）

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-7eaeb99e.bin` |
| 大小 | 1,793,744 B |
| SHA-256 | `7eaeb99efaeaa2b2adc26fb67bdc5be43008500a20c872ee4fa15cbea3e7af94` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash` @ 460800（COM5），`Hash of data verified.` |
| 上板核对 | 2026-12-20 21:58 复位启动；串口 `splash ink=1432` 后立即 `WiFi ok 192.168.10.140`、`sd: 50000 kHz probe 256 KiB in 148ms`、`web: http://192.168.10.140/ shot=psram ok heap=207216`；`/api/state` 返回 `mode=0 turn=180 page=1 rssi=-51`，页面与时钟正常 |
| 实测耗时 | 相框 `img: … load=319ms clear=25765ms drive=34061ms total=60167ms`（改前 drive 57.56 s、total 84.27 s）；翻页 `push=1713ms`（改前 1,984–1,993 ms）；`page=weather … t=44s`，校时后 `t=48s` 自动重画一次 |
| 稳定性 | 全程无 `Busy Timeout`、无 `WATCHDOG` 复位；点播一张图后 15 s 自动回天气页 |
| 主机测试 | 构建树 `test.ps1` 全 PASS |

### 本版改动（相对 f1adbcbd）

- `patches/GxEPD2_750c_GDEW075Z08.cpp`（本地库 `Documents/Arduino/libraries/GxEPD2/src/epd3c/` 同步改动）：`_writeScreenBuffer` / `_writeImage` / `_writeImagePart` 三处逐字节 `_transfer(data)` 改为行缓冲 + `_pSPIx->writeBytes()` 批量发送；48 KB 全屏写从约 355 ms 降到几十毫秒。
- `panel75.h`：`panelBegin()` 增加 `epd.selectSPI(SPI, SPISettings(10000000, MSBFIRST, SPI_MODE0))`，面板 SPI 由库默认 4 MHz 提到 10 MHz。
- `net75.h`：新增 `wifiKick()`（只发起连接）与 `wifiWait()`，`wifiJoin()` 复用两者；`clockSync()` 只调用 `configTzTime()` 后立即返回，不再用 20 s 的 `while` 等待。
- `GDEY075Z08_Standalone.ino` `setup()`：`panelBegin()` 后立即 `wifiKick()`，再执行 26 s 的 `panelShowColor()`，让 Wi‑Fi 关联与全刷并行；全刷后 `wifiWait()`；`clockSync()` 非阻塞，NTP 同步后由 `svcTick()` 的 recovered 分支触发重画。
- 其余页面、灰阶表、配置与网络请求逻辑未改。

### 回滚

烧回 `GDEY075Z08_Standalone-f1adbcbd.bin`（同目录）即可；注意同时要把本地 `GxEPD2_750c_GDEW075Z08.cpp` 换回旧版（`7eaeb99e` 旧固件也能在批量版驱动下运行，但 4 MHz 驱动与旧固件配套更接近原状）。

## 2026-12-19 凌晨 · f1adbcbd（SD 时钟改到 50 MHz，实际 40 MHz）

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-f1adbcbd.bin` |
| 大小 | 1,792,912 B |
| SHA-256 | `f1adbcbd379ed98e827cc6fe0ddb602be141045b3f97433c4842865b9b911c75` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash` @ 460800（COM5），`Hash of data verified.` |
| 上板核对 | 2026-12-19 00:54 复位启动；串口日志 `sd: 50000 kHz probe 256 KiB in 148ms`、`sd: ok 29830 MB 50000 kHz drive=0`，字体加载与联网后复检均为 148 ms；`/api/state` 返回 `page=0 mode=1 nlv=85 rssi=-47`，亮度调回 53 |
| 固件指纹 | 与新构建产物逐字节一致（1,792,912 B），与 b55a6925 仅 `sd75.h` 一处常量不同 |

### 本版改动（相对 b55a6925）

- `sd75.h`：`SD_FREQ` 由 `12500000UL` 改为 `50000000UL`（Arduino SD 库频率上限）。ESP32-S3 SPI 时钟源 80 MHz 只能整数分频，`spiFrequencyToClockDiv()` 会取不超过请求值的 40 MHz（80/2），所以实际跑 40 MHz；回退档位仍是 4 MHz / 2 MHz。
- 其余源码、屏幕驱动、灰阶校准表、页面全部未改。

## 2026-12-18 深夜 · b55a6925（修复版：串口保护、字体重试、BTC 解析、行情整组回退、逐行灰阶预览）

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-b55a6925.bin` |
| 大小 | 1,792,912 B |
| SHA-256 | `b55a6925e9bb54ad4e4025bc31edc31fa8c2c562a45c201831e9ae9b092885b0` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash` @ 460800（COM5）；第一次 @ 921600 传输中途掉线（`No more data to read from`），降速后重写成功 |
| 上板核对 | 写入后 Hash verified，另对 0x10000 独立回读校验通过；22:04:49 上电，22:19 及之后用 esptool `verify-flash 0x10000` 再与归档文件比对 digest matched；`/api/state` 返回 `nlv=85`、`mode=0`，`bright=53` |
| 指纹 | 设备返回的控制台为 98,339 字节（gzip 32,325 B），上一版 973593ab 为 97,876（gzip 32,106） |
| 自测 | 构建树 `test.ps1` 全 PASS（含新增串口保护/字体恢复/行情异常/离线重连/逐行灰阶对照用例） |

### 本版改动（相对 973593ab）

- `serial75.h`（新增）：串口逐行读取命令；单独的 `r`/`R` 不再触发清除配置，恢复出厂改为整行 `RESET` 后 30 秒内再发 `CONFIRM RESET`；保留 `n`、`p1`、`L255,0,0` 等快捷操作（旧式无换行快捷键空闲 250 ms 后执行）。
- `ft75.cpp` / `ft75.h`：主字体首次打开与重挂重试全失败后不再永久置 `gTried`；卡重挂成功或 30 秒冷却到期后清掉未完成的 FreeType 资源再重试，重挂会通知网页任务作废缩略图。
- `net75.h`：BTC 同步行情解析修正——不再跳过最新一根，取连续 288 根 5 分钟线（含未收盘当前线），涨跌幅相对最早一根开盘价；行情刷新改为先在临时 `MktTile` 上更新、校验通过才整项替换，失败保留上次完整数据并标「缓存」；日线不足 30 根不再覆盖旧数据。
- `pages75.h` / `GDEY075Z08_Standalone.ino`：公共顶栏给左侧文字留固定边界，长城市名先缩字号再截断（五字城市日期末端 x=666 → 626），不再压进时钟擦除区（x≥656）；离线时联网改后台重连，未校时日历/倒计时显示「时间未同步」等待提示并显示带日期的缓存天气，开机最多等 25 秒 Wi‑Fi。
- `imgcodec.h` / `img75.h` / `levels75.h` / `web/upload.js` / `web_assets.h`：上传预览与固件逐行档位表对齐（`/api/ref` 下发逐行数据，122,880 组输入逐组一致）；去掉每像素直方图统计；缩略图与 `/api/shot` 统一按采样点原始行号量化；两张相同的全局灰阶表合并定义。
- `sd75.h` / `web75.h`：网页预览读卡时限调整、新增超时诊断日志 `img: read failed offset=… retries=… deadline=…`。
- `alm75.h` / `config75.h` / `gfx75.h`：黄历缓存去掉未使用的彭祖百忌/吉神/凶煞字段并兼容旧缓存顺序；清理未用字体常量与分支。
- `tests/`：新增 `repair.cpp`（串口保护、字体重试、行情异常回退、离线重连），`core.cpp`、`schedule.cpp`、`console.mjs` 同步。
- **屏幕驱动、85 轮显影、逐行校准表未改**（`panel75.h` 未出现在本次 diff 中）。

### 上板实测（2026-12-18 22:05–22:13）

- 六个信息页依次出图正常：天气 → 行情 → 日历·黄历 → 倒计日 → 每日一句 → 热点；行情页三个指数各 30 根 K 线、金银各 109 点、比特币 288 点。
- 一张卡上照片完整显示 **84.27 秒**（读图 0.51 s、清屏 26.18 s、灰阶驱动 57.56 s）；停留 15 秒后自动回天气页；图库大图预览与上屏后 `/api/shot` 97,078 字节逐字节一致。
- 天气页两次快照只有时钟区 1,091 个像素变化（x 728–781、y 4–41）；图库读取期间按原设定自动翻到日历页命中预加载，绘制 3 ms、推屏 2.16 s。
- 图库 70 张全检：70 对缩略图/大图预览、268,800 个采样点全部一致；客户端重试 7 次后 0 失败；大图请求中位 1.65 s、最长 8.27 s。
- 读卡稳定性：联网后测速仅读到 124 KiB 自动重挂 1 次；板端有 66 次预览解码经内部重试成功、6 次超过时限（4.57–5.26 s）。读卡慢的物理原因未定位，本轮仅定位到软件侧的超时与诊断。

### 回滚

烧回 `GDEY075Z08_Standalone-973593ab.bin` 即可。

## 2026-12-18 晚 · 973593ab（六页版式：黄历并入日历，行情/倒计日/金句/热点重排）

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-973593ab.bin` |
| 大小 | 1,784,144 B |
| SHA-256 | `973593ab72f65f1e49fe52d97deb0f3c1f8ed7c3d582b3788f89afcbe45b1ceb` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash -z 0x10000` @ 921600（COM5） |
| 上板核对 | 写入后 Hash of data verified；19:40:04 起 `up` 重新计时；`/api/state` 返回 `nlv=85`、`mode=1`（相框在放图） |
| 自测 | `test.ps1` 全 PASS（核心 / 调度 / 控制台 / 预览 / 只读 SD） |

### 本版改动

- `pages75.h`：版面整体重排，信息页由七页并为**六页**——黄历数据并入日历页（右栏干支/宜忌/吉神），原第 7 页位置只留相框图片页。
  - 行情：三列紧凑格，名称 22B、价格 34B 独立成行，涨跌幅放进黑底圆角块（上涨）或白底描边块（下跌），底部「低 x / 高 y」文字标注。
  - 日历：格内数字与农历两行排版，今日用实心圆标记；倒计日、金句、热点同批改齐，统一 `bodyText/bodyBox` 辅助函数做基线居中与超宽降档。
- `control75.h`：`pageMask` 默认 `0x3F`（六页），`pSeqN=6`；`cfgSeqFix()` 兼容旧配置的黄历位（bit6 → 并入日历），`CMdQ::askJump()` 把旧页号 7 映射到日历页。
- `GDEY075Z08_Standalone.ino`：去掉 `PAGE_ALM`，黄历数据改在日历页 `enterPage()` 里取（当天 SD 缓存优先）。
- `web/`、`web_assets.h`：控制台按六页更新页签与跳页映射。
- `tests/`：核心、调度、控制台、预览测试随页数/页号调整同步。

### 回滚

烧回 `GDEY075Z08_Standalone-b9aa93e6.bin`（七页版式，同 86 级灰阶）即可。

## 2026-12-17 白天 · b9aa93e6（86 级满幅 VDH=0x3F，修红色）

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-b9aa93e6.bin` |
| 大小 | 1,782,400 B |
| SHA-256 | `b9aa93e68bc5d80449c06eb2c3da6eb31644ad09cf35bca40706641f9410e5a0` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash -z 0x10000` @ 460800（COM5） |
| 上板核对 | 写入后 Hash of data verified；`/api/state` 返回 `nlv=85`；点播 01_03_goku.bmp 正常出图（约 80 s） |

### 本版改动

- `img75.h`：`setCustomBwLut(..., vdh=0x3F, ...)` 从 0x2F 改回满幅 0x3F；85 轮 × 1 帧，共 86 级。
- `levels75.h`：`IMG_NLV = 85`、`IMG_ROUNDS[85]` 全 1；`IMG_ROW_F[24][86]` 由 2026-12-17 桥接固件实测 91 条竖条卡（VDH=0x3F，90 轮）生成：取第 5..85 条带（第 k 级 = 85-k 帧）PAVA 单调化，尾部 5 级补到纸白 174，再按各带首末锚定到 18~169 取整。
- `tests/core.cpp`（`frames==85`）、`tests/console.mjs`（`nlv:85`、`/ 85`）同步。
- `README.md`：灰阶说明、`stage` / `nlv` 范围同步为 85 轮 / 86 级。

### 选型依据（为什么从 0x2F 弱脉冲改回 0x3F 满幅）

2026-12-17 白天同批桥接梯子实测（91 条带，VDH 0x2F / 0x35 / 0x3A / 0x3F 各 90 轮，600 dpi 扫描，24 条行带）：
- VDH 越低，中暗灰阶的红色露底越重：中间亮度带 R−G 峰值 0x2F +54、0x35 +41、0x3A +37、0x3F +33；同图（01_03_goku.bmp 以板端缩略图为源，桥接按 18~169 锚定口径渲染）整图平均 R−G：0x2F +39.2、0x35 +30.8、0x3A +27.9、0x3F +25.7；R−G>35 像素占比 62.4% / 44.4% / 37.5% / 34.2%。
- 反之 VDH 越高可用级数越少：去重后有效级数 0x2F 72、0x35 68、0x3A 64、0x3F 61（band12），台阶 2.1→2.5 灰。
- 结论：0x3F 红色最低、亮度与原图最贴合（源均值 47.7 → 0x3F 实测 46.8；0x2F 53.9 偏亮），选它。
- 上板后 600 dpi 复测（01_03_goku.bmp）：平均 R−G +22.7（0x2F 版 +39.2），R−G>35 像素 21.4%（原 62.4%）。

### 已知限制

- 逐行带表未做横向亮度去偏（屏左暗右亮），只做了逐带端点锚定。
- 单张出图耗时：清屏约 22 s + 85 轮驱动约 57 s，全程约 79 s（74 级 73 轮版约 71 s）。

### 回滚

烧回 `GDEY075Z08_Standalone-679d3af8.bin`（74 级弱脉冲）或 `GDEY075Z08_Standalone-8866880c.bin`（38 级版）。

---

## 2026-12-17 · 679d3af8（74 级弱脉冲）

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-679d3af8.bin` |
| 大小 | 1,782,048 B |
| SHA-256 | `679d3af8daac671caba69c57c242b0b4709360fe13fddcdf4da57ff361d09ffd` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash -z 0x10000` @ 460800（COM5） |
| 上板核对 | 写入后 Hash of data verified；`/api/state` 返回 `nlv=73`；点播 tx_grad40 与 04_koshka24-robin-10567.bmp 正常出图 |

### 本版改动

- `img75.h`：`setCustomBwLut(..., vdh=0x2F, ...)`（原 `0x3F`），单帧脉冲能量约减半；73 轮 × 1 帧，共 74 级。
- `levels75.h`：`IMG_NLV = 73`、`IMG_ROUNDS[73]` 全 1；`IMG_ROW_F[24][74]` 由 2026-12-17 桥接固件实测的 74 条竖条卡（VDH=0x2F、74 轮）单调化 + 平滑得到，再按上一版各带首末两级锚定到 18~169 区间；`IMG_MAP_MODE = 2`、`IMG_SHADOW = 1.0` 不变。
- `img75.h` 注释同步（进度阶段 3..75 对应第 1..73 轮）。
- `imgcodec.h`：`bmpLevelLut()` 档位上限 64 → 96（73 档的预览 / 缩略图用）。
- `tests/core.cpp`、`tests/console.mjs`：37/38 的硬编码改成 73 轮、`nlv=73` 模拟值；`tools/check-sd.mjs` 补入库（测试脚本一直引用但仓库里缺失）。
- `README.md`：灰阶说明、`/api/state` 的 `stage` / `nlv` 范围、`release/` 目录说明同步。

### 实测（600 dpi 扫描仪扫屏，tx_grad40 暗渐变 v=0~40）

- 38 级版：跨 9 档，最大台阶约 11 灰；74 级版：跨 21 档，相邻档实测台阶多数 1~4 灰（个别 5~8 灰受扫描玻璃灰尘/污渍影响，读数噪声 ±2~5 灰）。暗背景上的竖条等值线基本消失。
- 亮度：比 38 级版略亮，v>18 时比线性目标 `18 + (169-18)·v/255` 高 8~15 灰（38 级版同区间高 0~5 灰）。
- 单张出图耗时：清屏约 22 s + 73 轮驱动约 49 s，全程约 71 s（38 级版 37 轮时约 40 s）。

### 已知限制

- 74 档表未做横向亮度去偏（屏左暗右亮），只做了逐带端点锚定。
- 扫描仪玻璃有固定污渍，不同批次的绝对亮度读数存在偏移，无法再做更细的绝对定标。

### 回滚

烧回 `GDEY075Z08_Standalone-8866880c.bin`（38 级版）或 `GDEY075Z08_Standalone-4bf1c210.bin`（20 档版）即可。

---

### 附：2026-12-16 · 8866880c（38 级）校验记录

`GDEY075Z08_Standalone-8866880c.bin` 是板子上正在跑的那一份（2026-12-16 凌晨刷入，`/api/state` 返回 `nlv=37`，`up` 随重启归零）。

### 镜像

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-8866880c.bin` |
| 大小 | 1,781,024 B |
| SHA‑256 | `8866880cbb9081e3080fca18425b272040b4eea930a190eb9ba06d7b105c6aaf` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash -z 0x10000` @ 921600（COM5） |
| IDF | v5.5.5，arduino‑esp32 |

### 本版改动

灰阶从 20 档（每轮 2 帧 × 17 + 1 帧 × 3）改为 **38 级：37 轮 × 1 帧/轮**，并改为**逐行带实测响应选档**：

- `levels75.h`：`IMG_NLV = 37`；新增 `IMG_ROW_F[24][38]`（24 条 20 行高的行带 × 38 档，600 dpi 扫实屏、去横向梯度并单调化），`imgRowMap(y)` 按行带插值生成 v→档位阈值，目标灰度 `18 + (169-18)·v/255`；`IMG_MAP_MODE = 2` 用 `IMG_REF_MEAS`。
- `img75.h`：`imgLoad()` 逐行调用 `imgRowMap` 分档（原来整屏一张 `bmpLevelLut`）。
- `imgcodec.h`：`bmpLevelLut()` 不再做 2%/99% 直方图拉伸，`L = v/255` 直接线性分档；`cuts[64]`。
- `web75.h`：`/api/state` 增加 `nlv`；`/api/ref` 增加 `mode`，网页预览用同一张 `IMG_REF_MEAS`；缩略图改用 `imgRefTable()`。
- `web/app.js`：灰阶进度按 `nlv` 显示；`web/upload.js`：去掉 2%/99% 拉伸，按 `mode` 决定是否摊到可达区间。
- `tests/`：核心/控制台/预览测试同步（38 档映射单调等），`test.ps1` 全 PASS。

依据：同一档在屏顶偏黑、屏底偏白（实拍竖条卡量到顶底差 20~30 灰），整屏一张表对不上；改为逐行带后，600 dpi 扫描对比（锚点黑 18 / 白 169）灯下静物 MAE 18.7→13.8、RMS 26.3→22.6，老树弯月 MAE 13.4；中间调（v 96~160）偏差 ≤8 灰，暗部（v<96）受 1 帧/轮黑端饱和限制仍偏亮约 40~55 灰。

### 上板核对

- `GET /api/state` 返回 `nlv=37`（旧版没有这个字段），开机后正常上线（`up` 重新计时），清屏后恢复原来配置的轮播。
- 未能完成整片读回比对：本机串口（COM5, CH343）读 flash 时两次报串口噪声/写超时，读回未成功；以 `build.ps1` 产物哈希与本文件一致 + `nlv` 字段为准。

### 回滚

烧回上一版镜像 `GDEY075Z08_Standalone-4bf1c210.bin`（见 git 历史）即可；该版是 20 档 + `IMG_PAPER_MATCH` 口径。整片备份 `flash_full_16MB.bin`（16,777,216 B，SHA‑256 `c97e760d…`）保存在本地 `H:\doubaofile\fw_backup_20261215\`，未入库。
