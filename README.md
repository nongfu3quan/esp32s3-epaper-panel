# GDEY075Z08 Standalone — ESP32-S3 7.5" 800×480 三色墨水屏桌面站

一块 800×480 黑白红（BWR，UC8179）墨水屏，ESP32-S3 N16R8 驱动，脱机运行：联网取天气、行情、新闻，七页轮播（第 7 页是 SD 卡图片页）。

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
7. 图片 — SD 卡 `/img` 里的一张，用**定版 24 档灰**上屏（见下）。**默认不进轮播**，只在网页点播或勾上「参与轮播」时才插在第六页之后

### 图片页（24 档灰）

一张图要用掉 53 s，所以它默认**不在轮播里**：轮播只跑 6 页信息页，图片页改成点播制——

- 网页「卡上 /img」里点任意缩略图 → 立刻推这一张上屏（`/api/page?n=7&img=<name>`）
- 想让它当背景常驻，就勾上「参与轮播」（`/api/cast?on=1`），此时它会插在第六页之后，按「固定/随机」决定出哪张
- 这个开关存 RAM，重启回到点播制（不占轮播时间）

刷新流程和 PC 端 `photo_gray24.py` 完全一致，24 档标定表也完全相同（TP 2…150，等距 0.034）：

1. 三色 OTP 全刷清场，约 26 s，把上一张的深墨真正擦净（快刷清不掉）
2. 由浅往深推 24 遍：第 23 级 TP=2（102 ms）先出，最后第 0 级 TP=150（3.1 s）
3. 单相位 LUT：只有 `0x23`(WK) 组的 (0,1) 驱动，电压 `0x40`=VSH1，TP 就是这一级的帧数；其余五组全零，已下墨的像素后续遍不再受力

一张图整体约 **53 s**（实机：清场 26.15–26.2 s + 驱动 26.3–26.4 s；PC 透传桥同配方 66 s），像素级量化在板上完成（PSRAM 里存 384 KB 级号表）。

**拉伸口径**：`lo = 2% 分位`、`hi = 99% 分位` 双端拉伸，和 PC 端 `photo_gray24.py` / `match_shot.py` 一字不差；切档用 **24 个**参考中点（第 24 档 = 纸白不驱动）。同源 BMP 交叉核对：档位差异 0%、灰度最大差 0。

**黑底上限**：第 0 档（TP150）实测反射率 0.209，也就是 8 位灰度 53；想要更黑只能整幅提亮换对比，或走三色全刷（单张 26 s，轮播里用不起）。

SD 卡约定：`/img/*.bmp`，**800×480**、未压缩、8 位灰度或 24 位真彩。转换用
`EPD_TestLab/EPD_SPI_Bridge/pc/make_sdimg.py <源图/文件夹> <输出文件夹> [fit=0.5] [blur=1.0]`。
竖图建议 `fit=0.60`，否则居中裁切会把主体切掉。没固定时随机抽一张，不会和上一轮重复。

注意：图片页不做时钟局部刷新（会把图戳个洞），也不参与预渲染（它自己清场、自己推 24 遍）。

### 图片上传（网页 → SD，免拔卡）

控制台多了「图片」页签，整条链路都在浏览器里跑，固件只收成品：

1. 直接选普通照片（JPG/PNG/WebP，可多选），不用先转格式
2. 点缩略图（或「放大/裁切」）进全屏裁切器：**拖动平移、滚轮缩放、±放大缩小、铺满 / 整图 / 复位**；画布本身就是 800×480 取景框，框内即上屏内容
3. 网页里算灰度 `(30R+59G+11B)/100`、2%/99% 分位拉伸、按 `REF` 中点归 24 级，**缩略图就是上屏效果**（同一套表、同一套分位，先看再传）
4. 打包 8 位 BMP（14+40 字节头 + 1024 调色板 + 384000 数据 = 385078 字节），`POST /api/put`

接口约定：

- `POST /api/put`，`Content-Type: application/octet-stream`，`X-Name` 头带文件名，body 就是 BMP 本体
- 设备先整包收进 400 KB PSRAM，收完校验（800×480、`comp=0`、8/24 位、文件长度 = 头偏移 + 像素字节）再一次性写 `/img/<name>.part` → `rename` 成 `.bmp`；不合格返回 400 并删掉半成品
- 收包过程一块 SD 都不碰：否则 appTask 的字形读卡会按住 VFS 锁几秒，TCP 窗口一停 `readBytes` 就返回 0，传输会在 50 KB 左右断掉（实测过）
- `GET /api/img` 返回 `{"n":30,"used":126976000,"fix":"02_gojo.bmp","cast":0,"items":[{"n":"01_cartoon.bmp","s":385078},…]}`；**板子正在推图时会返回 `{"items":null}`**（网页自动 8 s × 6 次重试，脚本必须先判 `items`）
- `GET /api/thumb?name=xxx.bmp` 返回 160×96 8 位灰度 BMP（16 438 B）——网页缩略图墙用。只 `seek` 读 96 行，不读整张 385 KB；拉伸用这 15 360 个样本估 2%/99% 分位，再按同一套 24 个中点还原，所以缩略图就是上屏效果。单张约 0.5 s
- `GET /api/cast?on=0|1` 图片页是否进轮播；`on` 省略则取反
- `GET /api/fix?name=xxx.bmp` 固定图片页出这一张；`name=0` 切回每轮随机（状态存 RAM，重启恢复随机）
- `GET /api/del?name=xxx.bmp` 删除（走 appTask 邮箱里 `SD.remove`，等 6 s 返回结果）
- 图片页时 `GET /api/shot` 返回 **400×240 8 位灰度预览**（97,078 B，`row[x] = REF[lv]*255`，2×2 取样），不再是空白纸

实测：单张 385078 B 收完 + 落盘 0.83–0.95 s，24 张 20.9 s。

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
- `img75.h` — 图片页：SD 读 BMP、2%/99% 拉伸 + 24 档量化、清场 + 24 遍推屏、读卡失败重试/重挂、点播/轮播开关
- `net75.h` — 天气 / 行情 / 新闻接口
- `sd75.h` — SD 挂载、日志、文件上传
- `lunar.h`, `lunar_tab.h`, `fest_solar.h` — 农历与节气
- `bootmsg.h` — 首屏文字位图
- `tools/` — 图标、农历表、金句、抓帧等 PC 侧脚本

## 校验工具（`tools/`）

- `grab_frame.py` / `grab_pages.py` — 抓 `/api/shot` 存图，和 PC 渲染做对比
- `make_calib.py` — 生成 800×480 校准卡（四角 L 标 + 24 条灰带 + 4 px 梳齿），查几何、档位、位序
- `match_shot.py` — 实拍 vs 卡上 BMP 的同相/反相相关，判断"屏上到底是哪张、方向对不对"
- `diag_img.py` — 抓 COM5 串口 + 触发图片页，看 `stretch lo..hi` 与 `load/clear/drive` 分段耗时
</content>
