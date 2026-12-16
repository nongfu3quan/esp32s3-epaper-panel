# 板载固件校验记录 · 2026-12-16

`GDEY075Z08_Standalone-8866880c.bin` 是板子上正在跑的那一份（2026-12-16 凌晨刷入，`/api/state` 返回 `nlv=37`，`up` 随重启归零）。

## 镜像

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-8866880c.bin` |
| 大小 | 1,781,024 B |
| SHA‑256 | `8866880cbb9081e3080fca18425b272040b4eea930a190eb9ba06d7b105c6aaf` |
| 写入位置 | `0x10000`（app0） |
| 写入方式 | esptool `write-flash -z 0x10000` @ 921600（COM5） |
| IDF | v5.5.5，arduino‑esp32 |

## 本版改动

灰阶从 20 档（每轮 2 帧 × 17 + 1 帧 × 3）改为 **38 级：37 轮 × 1 帧/轮**，并改为**逐行带实测响应选档**：

- `levels75.h`：`IMG_NLV = 37`；新增 `IMG_ROW_F[24][38]`（24 条 20 行高的行带 × 38 档，600 dpi 扫实屏、去横向梯度并单调化），`imgRowMap(y)` 按行带插值生成 v→档位阈值，目标灰度 `18 + (169-18)·v/255`；`IMG_MAP_MODE = 2` 用 `IMG_REF_MEAS`。
- `img75.h`：`imgLoad()` 逐行调用 `imgRowMap` 分档（原来整屏一张 `bmpLevelLut`）。
- `imgcodec.h`：`bmpLevelLut()` 不再做 2%/99% 直方图拉伸，`L = v/255` 直接线性分档；`cuts[64]`。
- `web75.h`：`/api/state` 增加 `nlv`；`/api/ref` 增加 `mode`，网页预览用同一张 `IMG_REF_MEAS`；缩略图改用 `imgRefTable()`。
- `web/app.js`：灰阶进度按 `nlv` 显示；`web/upload.js`：去掉 2%/99% 拉伸，按 `mode` 决定是否摊到可达区间。
- `tests/`：核心/控制台/预览测试同步（38 档映射单调等），`test.ps1` 全 PASS。

依据：同一档在屏顶偏黑、屏底偏白（实拍竖条卡量到顶底差 20~30 灰），整屏一张表对不上；改为逐行带后，600 dpi 扫描对比（锚点黑 18 / 白 169）灯下静物 MAE 18.7→13.8、RMS 26.3→22.6，老树弯月 MAE 13.4；中间调（v 96~160）偏差 ≤8 灰，暗部（v<96）受 1 帧/轮黑端饱和限制仍偏亮约 40~55 灰。

## 上板核对

- `GET /api/state` 返回 `nlv=37`（旧版没有这个字段），开机后正常上线（`up` 重新计时），清屏后恢复原来配置的轮播。
- 未能完成整片读回比对：本机串口（COM5, CH343）读 flash 时两次报串口噪声/写超时，读回未成功；以 `build.ps1` 产物哈希与本文件一致 + `nlv` 字段为准。

## 回滚

烧回上一版镜像 `GDEY075Z08_Standalone-4bf1c210.bin`（见 git 历史）即可；该版是 20 档 + `IMG_PAPER_MATCH` 口径。整片备份 `flash_full_16MB.bin`（16,777,216 B，SHA‑256 `c97e760d…`）保存在本地 `H:\doubaofile\fw_backup_20261215\`，未入库。