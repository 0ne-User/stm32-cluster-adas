# -*- coding: utf-8 -*-
"""把设计稿 PNG 转成 C 数组（RGB565），供嵌入式直接 blit。

用法：
    python ui_convert.py 设计稿.png
输出：
    ui_bg.c / ui_bg.h  —— 包含 480x272 的 RGB565 常量数组

要求：
    图片必须是 480x272（或同比例），格式 PNG/BMP/JPG 均可。
"""
import io
import os
import sys

from PIL import Image

W, H = 480, 272


def main():
    if len(sys.argv) < 2:
        print("用法: python ui_convert.py <设计稿.png>")
        return

    src = sys.argv[1]
    im = Image.open(src).convert("RGB")

    if im.size != (W, H):
        print("提示: 尺寸 %s 不是 %dx%d，将等比缩放并居中裁切" % (im.size, W, H))
        # 等比缩放到覆盖，再居中裁切
        scale = max(W / im.width, H / im.height)
        nw, nh = int(im.width * scale + 0.5), int(im.height * scale + 0.5)
        im = im.resize((nw, nh), Image.LANCZOS)
        left = (nw - W) // 2
        top = (nh - H) // 2
        im = im.crop((left, top, left + W, top + H))

    px = im.load()
    data = bytearray()
    for y in range(H):
        for x in range(W):
            r, g, b = px[x, y]
            v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | ((b & 0xF8) >> 3)
            data.append(v & 0xFF)
            data.append(v >> 8)

    out_c = os.path.join(os.path.dirname(os.path.abspath(src)), "ui_bg.c")
    out_h = os.path.join(os.path.dirname(os.path.abspath(src)), "ui_bg.h")

    with io.open(out_h, "w", encoding="utf-8", newline="\n") as f:
        f.write("#ifndef __UI_BG_H\n#define __UI_BG_H\n\n#include <stdint.h>\n\n")
        f.write("#define UI_BG_W   %d\n#define UI_BG_H   %d\n\n" % (W, H))
        f.write("extern const uint16_t ui_bg[UI_BG_W * UI_BG_H];\n\n#endif\n")

    with io.open(out_c, "w", encoding="utf-8", newline="\n") as f:
        f.write('/* 由 ui_convert.py 自动生成，源文件: %s */\n\n' % os.path.basename(src))
        f.write('#include "ui_bg.h"\n\n')
        f.write("const uint16_t ui_bg[UI_BG_W * UI_BG_H] =\n{\n")
        for i in range(0, len(data), 2):
            v = data[i] | (data[i + 1] << 8)
            f.write("0x%04X," % v)
            if (i // 2) % 12 == 11:
                f.write("\n")
        f.write("\n};\n")

    print("已生成: %s  (%d 字节 Flash)" % (out_c, W * H * 2))
    print("已生成: %s" % out_h)


if __name__ == "__main__":
    main()
