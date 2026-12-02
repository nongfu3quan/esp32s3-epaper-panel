# GDEY075Z08 Standalone — ESP32-S3 7.5" 800×480 三色墨水屏桌面站

一块 800×480 黑白红（BWR，UC8179）墨水屏，ESP32-S3 N16R8 驱动，脱机运行：联网取天气、行情、新闻，六页轮播。

## 硬件

| 项目 | 说明 |
| --- | --- |
| 主控 | ESP32-S3 N16R8（16 MB flash + 8 MB octal PSRAM） |
| 屏 | GDEY075Z08 / UC8179，800×480，黑白红 |
| 屏脚 | CS=10 DC=9 RST=8 BUSY=18 SCK=12 MOSI=11 MISO=13 |
| 板载灯 | WS2812（ESP32-S3-1 集成），数据脚 GPIO48；连网中蓝 / 在线色轮 / 断网红 / 推完一页白闪 120 ms |
| SD | CS=21 SCK=47 MOSI=42 MISO=14，40 MHz（48 让给板载 WS2812） |

## 文字渲染

字体不烧 flash，全部放 SD 卡 `/fonts/`，运行时用**自己交叉编译的 FreeType 本体**渲染：

- Regular + Bold 双 face（`/fonts/msyh.ttc`、`/fonts/msyhbd.ttc`），Bold 走真粗体，缺 Bold 时退 1 px 伪粗。
- 固定 `FT_LOAD_TARGET_MONO | FT_LOAD_NO_HINTING`，不出灰度：TrueType 轮廓直接出 1bpp。
- 字号只保留 8 档：**14 / 16 / 20 / 22 / 30 / 48 / 122 / 232**。
- 字形走 LRU 缓存（1000 槽，≥36 px pinned），字体文件按 4 KB 分块按需读取（128 块页缓存），不做整份载入。
- 首屏「正在连接网络」是烤进固件的小位图（`bootmsg.h`），SD 不在也能显示。

## 页面

1. 天气 — 今日实况 + 七日预报
2. 日历 — 月历、农历、节气、节日
3. 市场 — 上证 / 深证 / 沪深300 / 黄金 / 白银 / 比特币，六格分时与 30 日 K
4. 倒计时 — 发薪日、月底、元旦、春节
5. 每日金句
6. 全球热点

实机抓帧（`preview/`）：

| 天气 | 日历 | 市场 |
| --- | --- | --- |
| ![](preview/device_weather.png) | ![](preview/device_calendar.png) | ![](preview/device_market.png) |

字体文件（微软雅黑）不随仓库分发，需自行从系统字体拷到 `SD:/fonts/msyh.ttc` 与 `SD:/fonts/msyhbd.ttc`；也可以换成思源黑体等开源字体，但 CFF(OTF) 只能出灰度位图再二值化，速度和细笔画表现都会差一些。

## 编译

需要 ESP32 Arduino core 与预编译的 FreeType 库（`FreeTypeXS3`，`libfreetype.a` 放 `src/esp32s3/`）。

```
arduino-cli compile --fqbn esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom14 .
```

串口 `115200`，开机首屏约 65–75 s（联网 + 时钟同步）。

## 目录

- `GDEY075Z08_Standalone.ino` — setup / 页面调度 / 预渲染
- `gfx75.h` — 画布、图标、文字接口与 8 档字号表
- `ft75.*` — FreeType 接入层：PSRAM 分配钩子、SD 分页 FT_Stream、字形 LRU
- `pages75.h` — 六页排版
- `net75.h` — 天气 / 行情 / 新闻接口
- `sd75.h` — SD 挂载、日志、文件上传
- `lunar.h`, `lunar_tab.h`, `fest_solar.h` — 农历与节气
- `bootmsg.h` — 首屏文字位图
- `tools/` — 图标、农历表、金句、抓帧等 PC 侧脚本
</content>
