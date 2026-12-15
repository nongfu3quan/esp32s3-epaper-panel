# 板载固件校验记录 · 2026-12-15

`GDEY075Z08_Standalone-9cc4b6a1.bin` 就是板子上正在跑的那一份，不是重新编译的近似版本。
判定方法是从物理 flash 整片读回再切段比对，不是看版本号。

## 镜像

| 项目 | 值 |
| --- | --- |
| 文件 | `GDEY075Z08_Standalone-9cc4b6a1.bin` |
| 大小 | 1,781,840 B |
| SHA‑256 | `9cc4b6a161235fe2311f805c00c3630da2fc07d08794958970dc4756f00ec3c0` |
| 写入位置 | `0x10000`（app0） |
| 镜像内编译日期 | `Dec 14 2026` |
| IDF | v5.5.5，arduino‑esp32 |

## 读回比对

```
esptool --chip esp32s3 -p COM5 -b 921600 read_flash 0x0 0x1000000 flash_full_16MB.bin
```

- 整片 16,777,216 B，SHA‑256 `c97e760dc914574aced7b7ed18d954b44face4e6be6365e87151743bf6897d1e`，耗时 237.9 s（564.1 kbit/s）。
- 从 `0x10000` 切出 1,781,840 B，SHA‑256 与本目录的 `bin` **逐字节相同**。
- app 结尾之后为连续 `FF`，没有第二份固件或旧镜像残留。

## flash 布局（从读回镜像里解出的实际分区表）

| 偏移 | 大小 | 名称 | 状态 |
| --- | --- | --- | --- |
| `0x000000` | — | bootloader | `e9 03 02 4f…`，3 段，正常 |
| `0x008000` | 4 KB | 分区表 | 魔数 `aa 50` 校验通过，四项与 `partitions.csv` 一致 |
| `0x009000` | 20 KB | nvs | 有数据 |
| `0x00E000` | 8 KB | otadata | `seq=1`、CRC `9a984347`，指向 app0；单槽，无 A/B |
| `0x010000` | 14 MB | app0 | 占用 1,781,840 B（12.1%） |
| `0xE10000` | 1.9 MB | spiffs | 全 `FF`，未使用；字体和照片都在 SD 卡 |

## 该镜像对应的源码状态

`node tools/pack-web.mjs --check` 与 `./test.ps1` 全绿，控制台打包结果 97,659 B / gzip 31,956 B，
与设备实际返回的 97,659 B 页面一致。

```
PASS: configuration round-trip, 256 masks, timers, UTF-8, dates and filenames
PASS: interrupted write, flush, rename, rollback and startup recovery
PASS: bounded image reads, partial overwrite, retries, deadline and tail
PASS: 64-bit SD capacity, invalid and failed snapshots, full and empty card
PASS: directory completion, truncated and failed SD reads, size and existence checks
PASS: 40 + 5 pages, cached read, invalidation, wrap, expiry, incomplete scan and large/uncached fallback
PASS: 8/24-bit BMP, color palette, both orientations, thumbnail parity, bad headers and short reads
PASS: 4 full-size images x 20 passes, both bit planes checked per pixel (37 pulse frames)
PASS: 200000 reference LRU operations with collisions, eviction and reset
PASS: production scheduler, 24-hour wait through wrap, interval reset, temporary photo, queued mode switch, ordered pages, prefetch and Wi-Fi rollback
PASS: packed console 97659 bytes, gzip 31956 bytes, 4 inline scripts
PASS: 133 个脚本引用元素全部存在，78 个顶层函数
ALL PASS: 控制台交互测试
PASS: 只读 SD 检查、目录分页、忙状态、文件名编码、像素校验和设备重挂
```

## 备份时的设备状态

```
page=7 mode=1(信息轮播) seq=0,6,1,2,3,4,5 city=卢龙 bright=55
ieve=120 pm=127 sdt=31260147712 sdu=136298496 free=156600
rssi=-49 ssid=TP_LINK_DE70 ip=192.168.10.140
/img 52 张 BMP（20.0 MB）  /fonts 3 个（48.8 MB）  /quotes 7 段
```

## 回滚

```
# 整片（含分区表与 nvs）
esptool --chip esp32s3 -p COM5 -b 460800 --before default_reset --after hard_reset \
  write_flash -z 0x0 flash_full_16MB.bin

# 只回滚应用
esptool --chip esp32s3 -p COM5 -b 460800 --before default_reset --after hard_reset \
  write_flash -z 0x10000 GDEY075Z08_Standalone-9cc4b6a1.bin
```

整片备份与 `备份说明.md` 存在本机 `H:\doubaofile\fw_backup_20261215\`，不进仓库（16 MB）。