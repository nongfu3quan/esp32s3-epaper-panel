# 板载固件校验记录 · 2026-12-15

`GDEY075Z08_Standalone-4bf1c210.bin` 就是板子上正在跑的那一份。判定方法是从物理 flash 读回再比对，不是看版本号。

## 镜像

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-4bf1c210.bin` |
| 大小 | 1,781,952 B |
| SHA‑256 | `4bf1c210b8df1d63931c13225e5624da82948b102a1b8c6ef3d8a3b4344cb85d` |
| 写入位置 | `0x10000`（app0） |
| 写入耗时 | 17.9 s @ 921600（压缩后 1,112,701 B，798.3 kbit/s） |
| IDF | v5.5.5，arduino‑esp32 |

## 本版改动

灰阶映射改为“先摊到面板可达区间再分档”（`levels75.h` 的 `IMG_PAPER_MATCH 1`）：

- `imgcodec.h`：`bmpLevelLut()` 在 `shadow` 之后加 `L = ref[0] + (ref[nlv] - ref[0]) * L`，上屏与缩略图共用。
- `web75.h`：`/api/ref` 增加 `pm` 字段，网页不再自带一套映射。
- `web/upload.js`：`iLut()` 按 `pm` 施加同一行缩放。
- `tests/console.mjs`、`tests/preview.mjs`：mock 补 `pm:1`，测试走真实路径。
- `README.md`：补一段映射说明。

依据是灰阶对照卡实拍：旧做法在暗部 0/12/24/36/48/60 上只剩 4 级（36、48、60 三档同为一种墨量），高光 195–255 末三级同值还出现倒挂；改后暗部六档全部分开、高光六级单调，整幅反差不变（31→152 对 30→153）。

## 读回比对

```
esptool --chip esp32s3 -p COM5 -b 921600 read_flash 0x10000 0x1B30C0 app_B_0x10000.bin
```

- 读回 1,781,952 B，耗时 24.2 s（589.2 kbit/s）。
- 读回镜像的 SHA‑256 与本目录 `bin` **逐字节相同**：`4bf1c210…4cb85d`。
- 写入时 esptool 自身的 `Hash of data verified` 同时通过。

## flash 布局（沿用上一版解出的实际分区表，本版未改动分区）

| 偏移 | 大小 | 名称 | 状态 |
| --- | --- | --- | --- |
| `0x0` | 4 KB | bootloader | `e9 03 02 4f`，3 段 |
| `0x8000` | 4 KB | partition table | 魔数 `aa50` |
| `0x9000` | 20 KB | nvs | 有数据 |
| `0xE000` | 8 KB | otadata | seq=1，指向 app0，单槽无 A/B |
| `0x10000` | 14 MB | app0 | 本镜像，占 12% |
| `0xE10000` | 1.9 MB | spiffs | 未使用（全 `FF`） |

## 上板自检

- `GET /api/ref` 返回 `pm=1`、`shadow=1.2`、`ref[0]=0.0494`、`ref[20]=0.9099`，三处映射口径一致。
- `GET /api/img?start=0` 列出 53 张，SD 容量 31,260,147,712 B / 已用 136,691,712 B，未出现重挂循环。
- 相框轮播继续按 120 s 换图，初始清屏与 20 轮灰阶驱动正常完成。

## 回滚

把 `levels75.h` 的 `IMG_PAPER_MATCH` 置 0 重新编译，即回到上一版映射；或直接烧回上一版镜像 `9cc4b6a1…`（见 git 历史）。整片备份 `flash_full_16MB.bin`（16,777,216 B，SHA‑256 `c97e760d…`）保存在本地 `H:\doubaofile\fw_backup_20261215\`，未入库。