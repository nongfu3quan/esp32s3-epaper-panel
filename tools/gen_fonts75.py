# Generate the glyph tables for the 800x480 standalone build, using the SAME ttf
# files and the SAME 195 threshold the PC renderer uses, so glyphs land pixel for
# pixel like the PC preview instead of a look-alike face.
#
# Output is three files instead of one 58 MB C source:
#   fontbin/<name>.bin   raw table bytes (index / bitmap, little endian)
#   fonts_blob.S         one .incbin per table, so the compiler never parses hex
#   fonts_meta.cpp       the handful of scalar constants (glyph height, count)
#   fonts_ext.h          extern declarations only
# Assembling megabytes of binary is seconds; compiling 58 MB of "0xAB," was nine
# minutes.  The bins live outside the sketch (ASCII path) because the assembler
# chokes on the non-ASCII project path.
import os
import struct
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_CPP = os.path.join(HERE, "fonts_meta.cpp")
OUT_H = os.path.join(HERE, "fonts_ext.h")
OUT_S = os.path.join(HERE, "fonts_blob.S")
BIN = r"C:\fontbin"          # ASCII path on purpose: .incbin goes through this
DENG = r"C:\Windows\Fonts\Dengb.ttf"     # PC: "DENG"  (等线 Bold)
MSYH = r"C:\Windows\Fonts\msyh.ttc"      # PC: "MSYH"  (雅黑 regular)
MSYHB = r"C:\Windows\Fonts\msyhbd.ttc"   # PC: "MSYHB" (雅黑 Bold)

POOL = (
    "秦皇岛河北海港区天气体感湿度风速气压空气质量明日最高最低今日今天明天昨"
    "日历农历年月份日星期一二三四五六天正冬腊月闰初十廿卅节春节元宵清朗端午中"
    "秋国庆元旦除夕末立春雨水惊蛰谷雨立夏小满芒种夏至小暑大暑处暑白露秋分霜降"
    "冬天小雪大雪至寒甲乙丙丁戊己庚辛壬癸子丑寅卯辰巳午未申酉戌亥"
    "倒计时距离发薪已过无未将要还有多少亮小时分秒度"
    "市场沪深证创板业比特币黄金白银美元原油涨跌平幅额成交价开收最高最低指数"
    "全球热点新闻头条中国国际社会科技财经体育娱乐健康军事"
    "每日提醒早安晚安午安你好好梦睡觉得啦吧呢啊喔哦嘛呀很真好慢慢来过把每"
    "成自己想要样慌忙是成年人状态与其抱怨如手做事静路就宽比一点够温暖"
    "晴间多云阴小雨中大雨暴雨雷阵雪雾霾沙尘冻冰雹伴局部转东风南西北微阵强"
    "优良好轻中重严重污染穿衣外冷热暖凉舒适寒潮降温大风"
    "风力级东南西北偏清劲飓相对降水概率极光出落升"
    "沪深上证深证创业比特以太黄金白银美元原油"
    "跌涨平今开最高最低成交额指数"
    "上证指数深证成指创业板科创新纳斯达克标普道琼斯恒生美元盎司发薪月底周末年终"
    "全球热点国际社会科技财经体育娱乐健康军事产经"
)
POOL = "".join(POOL)

# 黄历条用到的字：建除十二神、十二值神、二十八宿、生肖与冲煞、常见宜忌词。
ALM = (
    "青龙明堂天刑朱雀金匮天德玉堂天牢玄武司命勾陈白虎值神宿凶吉冲煞东西南北"
    "建除满平定执破危成收开闭角亢氐房心尾箕斗牛女虚危室壁奎娄胃昴毕觜参井鬼柳星张翼轸"
    "鼠牛虎兔龙蛇马羊猴鸡狗猪命互禄"
    "宜忌祭祀祈福求嗣开光解除理发会亲友栽种纳畜牧养动土破土安葬启钻修坟立碑谢土"
    "移徙入宅出火拆卸开市纳财交易立券挂匾纳采订盟问名嫁娶结婚冠笄出行修造上梁竖柱"
    "开渠掘井造仓造屋筑堤补垣塞穴平治道涂整手足甲沐浴剃头求医治病针灸裁衣结网坏垣"
    "伐木捕捉畋猎取渔经络酝酿开池穿井修门作厕破屋造庙造车器造船求医经络除服成服"
    "移柩入殓修山筑堤塞穴立券交易纳婿裁衣冠笄"
)
POOL = POOL + ALM

GB_COMMON = "°℃·—…“”‘’、。，：；！？（）《》【】￥%/-+×÷≈▲▼●○◆"

TH = 60   # PC quantizes at 195 on white paper => ink where coverage > 0.235
TH_G = 113  # same cut for GRAY text (fill 120): 135*a > 60 => a > 0.444


def gb2312_chars():
    out = []
    for hi in range(0xA1, 0xF8):        # A1..F7 = symbols + level-1 + level-2 (6763)
        for lo in range(0xA1, 0xFF):
            try:
                out.append(bytes([hi, lo]).decode("gb2312"))
            except Exception:
                pass
    return out


def bit_rows(img, px, th=TH):
    bits = img.point(lambda v: 255 if v >= th else 0).convert("1")
    return [bits.crop((0, r, img.width, r + 1)).tobytes() for r in range(px)]


def cjk_table(chars, px, path, th=TH):
    """Full line box (asc+desc) so no stroke is clipped, drawn with the same top
    anchor the PC uses: bitmap row 0 is page row y."""
    font = ImageFont.truetype(path, px, index=0)
    asc, desc = font.getmetrics()
    H = asc + desc
    out = []
    for ch in chars:
        img = Image.new("L", (px, H), 0)
        ImageDraw.Draw(img).text((px / 2, 0), ch, font=font, fill=255, anchor="ma")
        out.append(b"".join(bit_rows(img, H, th)))
    return out, H


def ascii_table(px, path, chars=None, th=TH):
    font = ImageFont.truetype(path, px, index=0)
    asc, desc = font.getmetrics()
    H = asc + desc
    idx, adv, off, bm = [], [], [], []
    pos = 0
    for ch in sorted(set(chars or [chr(c) for c in range(0x20, 0x7F)]), key=ord):
        # advance kept in tenths so long numeric strings do not drift from Pillow
        w10 = int(round(font.getlength(ch) * 10))
        w = max(1, (w10 + 9) // 10)
        img = Image.new("L", (w, H), 0)
        ImageDraw.Draw(img).text((0, 0), ch, font=font, fill=255, anchor="la")
        raw = b"".join(bit_rows(img, H, th))
        idx.append(ord(ch)); adv.append(w10); off.append(pos); bm.append(raw); pos += len(raw)
    return idx, adv, off, bm, H


def emit_bytes(f, vals, per=32):
    """One array per font table but wrapped, otherwise the sketch's prototype pass
    chokes on a 300 KB single line."""
    for i in range(0, len(vals), per):
        f.write(",".join(vals[i:i + per]))
        if i + per < len(vals):
            f.write(",")
        f.write("\n")


DECLS = []          # extern declarations collected for the small header
ASM = []            # flasher/assembler manifest
META = []           # scalar constants for fonts_meta.cpp


def blob(name, data, align=4):
    """Drop one table as a raw .bin and emit the .incbin stanza that maps it to
    the symbol the header declares."""
    fn = os.path.join(BIN, name + ".bin")
    with open(fn, "wb") as f:
        f.write(data)
    ASM.append("\t.section .rodata")
    ASM.append("\t.global %s" % name)
    ASM.append("\t.balign %d" % align)
    ASM.append("%s:" % name)
    ASM.append('\t.incbin "%s"' % fn.replace("\\", "/"))
    ASM.append("")


def decl_scalar(name):
    DECLS.append("extern const uint16_t %s_h;" % name)
    DECLS.append("extern const uint16_t %s_n;" % name)


def emit_cjk(name, chars, px, path, th=TH):
    chars = sorted(set(chars))
    bms, H = cjk_table(chars, px, path, th)
    blob(name + "_idx", b"".join(struct.pack("<I", ord(c)) for c in chars))
    blob(name + "_bm", b"".join(bms), align=1)
    META.append("const uint16_t %s_h = %d;" % (name, H))
    META.append("const uint16_t %s_n = %d;" % (name, len(chars)))
    decl_scalar(name)
    DECLS.append("extern const uint32_t %s_idx[];" % name)
    DECLS.append("extern const uint8_t %s_bm[];" % name)


def emit_ascii(name, px, path, chars=None, th=TH):
    idx, adv, off, bm, H = ascii_table(px, path, chars, th)
    blob(name + "_idx", b"".join(struct.pack("<I", c) for c in idx))
    blob(name + "_adv", b"".join(struct.pack("<H", a) for a in adv), align=2)
    blob(name + "_off", b"".join(struct.pack("<H", o) for o in off), align=2)
    blob(name + "_bm", b"".join(bm), align=1)
    META.append("const uint16_t %s_h = %d;" % (name, H))
    META.append("const uint16_t %s_n = %d;" % (name, len(idx)))
    decl_scalar(name)
    DECLS.append("extern const uint32_t %s_idx[];" % name)
    DECLS.append("extern const uint16_t %s_adv[];" % name)
    DECLS.append("extern const uint16_t %s_off[];" % name)
    DECLS.append("extern const uint8_t %s_bm[];" % name)


def source_chars():
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = []
    for fn in sorted(os.listdir(here)):
        if not fn.endswith((".h", ".ino", ".txt")):
            continue
        if fn.startswith(("fonts75", "icons75")):
            continue
        try:
            out.append(open(os.path.join(here, fn), encoding="utf-8", errors="ignore").read())
        except Exception:
            pass
    return "".join(ch for ch in "".join(out) if "\u4e00" <= ch <= "\u9fff")


def main():
    full = gb2312_chars() + list(GB_COMMON)
    pool = POOL + source_chars() + GB_COMMON
    numchars = list("0123456789-°/:.,% ")
    # face per size, copied from the PC page modules: numbers/headlines in 等线,
    # city line / weather word / daily sentence in 雅黑 Bold, labels in 雅黑.
    CJK = (("c34", 34, MSYHB), ("c64", 64, MSYHB),
           ("c28b", 28, MSYHB), ("c30b", 30, MSYHB),
           ("c22", 22, MSYH), ("c20", 20, MSYH),
           ("c16", 16, MSYH), ("c15", 15, MSYH), ("c48", 48, MSYH),
           ("c24b", 24, MSYHB), ("c14", 14, MSYH), ("c15b", 15, MSYHB),
           ("c30", 30, MSYH))
    ASC = (("a15", 15, MSYH, numchars + list("km/hPa/m2AQI%")),
           ("a16", 16, MSYH, None),
           ("a20", 20, MSYH, None),
           ("a22", 22, DENG, None),
           ("a27b", 27, DENG, numchars + list("km/hPa%")),
           ("a28b", 28, MSYHB, numchars + list("km/hPa%")),
           ("a30b", 30, MSYHB, numchars + list("km/hPa%")),
           ("a46b", 46, DENG, None),
           ("a26b", 26, DENG, numchars + list("km/hPa%")),
           ("a34b", 34, DENG, numchars + list("km/hPa%")),
           ("a24b", 24, MSYHB, None),
           ("a38", 38, DENG, numchars),    # calendar day numbers are DENG 38
           ("a26s", 26, MSYHB, numchars + list("+")),   # countdown dates: MSYHB 26
           ("a14", 14, MSYH, None),
           ("a15b", 15, MSYHB, None),
           ("a30", 30, MSYH, None),
           ("a21", 21, MSYH, None),
           ("n54b", 54, DENG, numchars),
           ("n58b", 58, DENG, numchars),
           ("n76b", 76, DENG, numchars),   # the big-degree mark, user asked for a larger one
           ("n122b", 122, DENG, numchars),
           ("n160b", 160, DENG, numchars),
           ("n232b", 232, DENG, numchars))
    if not os.path.isdir(BIN):
        os.makedirs(BIN)
    for fn in os.listdir(BIN):          # stale bins from an earlier run
        if fn.endswith(".bin"):
            os.remove(os.path.join(BIN, fn))

    # news headlines are arbitrary text, so the title size carries the full set
    emit_cjk("c21", full, 21, MSYH)
    # daily-quote ladder: the PC searches even sizes from 104 down, so the
    # common lengths (11-15 chars) land on 64/56/52/48 -- bake all four
    emit_cjk("c56", full, 56, MSYHB)
    emit_cjk("c52", full, 52, MSYHB)
    emit_cjk("c48b", full, 48, MSYHB)
    # every arbitrary-text size now carries the whole GB2312 set (6763), so a
    # new sentence never silently loses a glyph
    emit_cjk("c34", full, 34, MSYHB)
    emit_cjk("c64", full, 64, MSYHB)
    for name, px, path in CJK[2:]:
        if name in ("c14", "c15b"):
            continue                     # 黄历条用这两档，见下方全量烤字
        emit_cjk(name, pool, px, path)
    # 黄历是联网文本，词库不固定：宜/忌这两档直接烤满 GB2312
    emit_cjk("c14", full, 14, MSYH)
    emit_cjk("c15b", full, 15, MSYHB)
    for name, px, path, chars in ASC:
        emit_ascii(name, px, path, chars)
    # GRAY text (fill 120) survives the 195 cut only where coverage > 44%, so
    # the PC's grey labels are visibly thinner. Bake a second copy of every
    # size that is drawn in grey with that stricter cut.
    for name, px, path in (("c16g", 16, MSYH), ("c20g", 20, MSYH),
                           ("c22g", 22, MSYH), ("c15g", 15, MSYH),
                           ("c14g", 14, MSYH), ("c30g", 30, MSYH),
                           ("c48g", 48, MSYH), ("c15bg", 15, MSYHB)):
        emit_cjk(name, pool, px, path, TH_G)
    emit_ascii("a22dg", 22, DENG, numchars + list("+"), TH_G)   # market +/- grey
    for name, px, path in (("a16g", 16, MSYH), ("a20g", 20, MSYH),
                           ("a22g", 22, MSYH), ("a15g", 15, MSYH),
                           ("a14g", 14, MSYH), ("a30g", 30, MSYH),
                           ("a48g", 48, MSYH), ("a15bg", 15, MSYHB)):
        emit_ascii(name, px, path, None, TH_G)

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as f:
        f.write("// Generated by tools/gen_fonts75.py -- do not edit.\n"
                "// Only the scalar glyph metrics live in C; the tables themselves\n"
                "// are assembled straight from fontbin/*.bin by fonts_blob.S.\n"
                "#include <Arduino.h>\n#include \"fonts_ext.h\"\n\n")
        f.write("\n".join(META))
        f.write("\n")
    with open(OUT_S, "w", encoding="utf-8", newline="\n") as s:
        s.write("// Generated by tools/gen_fonts75.py -- do not edit.\n"
                "// .rodata blobs assembled from fontbin/*.bin; no C text to parse.\n")
        s.write("\n".join(ASM))
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as h:
        h.write("// Generated by tools/gen_fonts75.py -- do not edit.\n"
                "// Declarations only: the tables are assembled by fonts_blob.S.\n"
                "#pragma once\n#include <Arduino.h>\n\n")
        h.write("\n".join(DECLS))
        h.write("\n")
    total = sum(os.path.getsize(os.path.join(BIN, fn)) for fn in os.listdir(BIN))
    print("wrote", OUT_CPP, OUT_S, OUT_H, "blobs:", total, "B in", BIN,
          "faces: Deng/MSYH/MSYHB, th=60/113 grey")


if __name__ == "__main__":
    main()







