# One-off cleanup helper: delete whole function bodies by signature substring.
# Brace-matched, so nested { } inside the body are handled. Also drops the
# comment lines directly above the signature (dead code usually carries one).
import sys, io, re

def strip(path, sigs):
    src = io.open(path, encoding='utf-8').read().split('\n')
    removed = []
    for sig in sigs:
        idx = None
        for i, line in enumerate(src):
            if sig in line and ('(' in line):
                idx = i
                break
        if idx is None:
            print('  MISS', sig)
            continue
        # walk to opening brace, then brace-match
        start = idx
        j = idx
        depth = 0
        opened = False
        while j < len(src):
            depth += src[j].count('{') - src[j].count('}')
            if '{' in src[j]:
                opened = True
            if opened and depth == 0:
                break
            j += 1
        # comments directly above
        k = start - 1
        while k >= 0 and src[k].strip().startswith('//'):
            k -= 1
        start = k + 1
        del src[start:j + 1]
        removed.append(sig)
    io.open(path, 'w', encoding='utf-8', newline='\n').write('\n'.join(src))
    print(path, 'removed', len(removed), 'of', len(sigs))

strip(r'C:\Users\Administrator\Desktop\工具\E-Paper_ESP8266_Driver_Board_Code\GDEY075Z08_Standalone\gfx75.h',
      ['void disc(', 'void roundRect(', 'bool hasGlyph('])
strip(r'C:\Users\Administrator\Desktop\工具\E-Paper_ESP8266_Driver_Board_Code\GDEY075Z08_Standalone\pages75.h',
      ['static int numFmt(', 'static int wrapQuote('])
strip(r'C:\Users\Administrator\Desktop\工具\E-Paper_ESP8266_Driver_Board_Code\GDEY075Z08_Standalone\lunar.h',
      ['static int lunarYearOf(', 'static const char* ganziYear(', 'static const char* zodiacOf(',
       'static void ganziDay(', 'static bool lunarLabel('])
strip(r'C:\Users\Administrator\Desktop\工具\E-Paper_ESP8266_Driver_Board_Code\GDEY075Z08_Standalone\net75.h',
      ['static void tencentRows(', 'bool fetchMarket(', 'struct Almanac {', 'static void almFlat(',
       'static bool fetchAlmanac('])
strip(r'C:\Users\Administrator\Desktop\工具\E-Paper_ESP8266_Driver_Board_Code\GDEY075Z08_Standalone\sd75.h',
      ['bool fontRead(', 'void sdUploadFile(', 'void fontLoadSerial(', 'void fontPush(',
       'void fontFetch(', 'void sdBench()'])
