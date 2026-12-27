# 生成应用程序图标 app.ico（纯标准库，无需 Pillow）
# 设计：深色圆角底 + 青色下载箭头（左）+ 绿色上传箭头（右）
import struct
import os

def render(size):
    """渲染 size x size 像素，返回按行存储的 (r, g, b, a) 列表"""
    px = [[(0, 0, 0, 0) for _ in range(size)] for _ in range(size)]

    # 圆角矩形背景
    radius = max(2, size // 6)
    bg = (30, 34, 52, 255)
    for y in range(size):
        for x in range(size):
            cx = min(max(x, radius), size - 1 - radius)
            cy = min(max(y, radius), size - 1 - radius)
            if (x - cx) ** 2 + (y - cy) ** 2 <= radius ** 2:
                px[y][x] = bg

    def put(x, y, color):
        if 0 <= x < size and 0 <= y < size and px[y][x][3] > 0:
            px[y][x] = color

    def fill_rect(x0, x1, y0, y1, color):
        for y in range(y0, y1):
            for x in range(x0, x1):
                put(x, y, color)

    def fill_triangle_down(cx, y_top, y_bottom, hw_top, color):
        # 尖端朝下的三角形
        span = max(1, y_bottom - y_top)
        for y in range(y_top, y_bottom):
            hw = hw_top * (1.0 - (y - y_top) / span)
            for x in range(int(cx - hw), int(cx + hw) + 1):
                put(x, y, color)

    def fill_triangle_up(cx, y_top, y_bottom, hw_bottom, color):
        # 尖端朝上的三角形
        span = max(1, y_bottom - y_top)
        for y in range(y_top, y_bottom):
            hw = hw_bottom * ((y - y_top) / span)
            for x in range(int(cx - hw), int(cx + hw) + 1):
                put(x, y, color)

    s = size / 32.0  # 以 32px 为基准缩放
    shaft_w = max(2, round(3 * s))
    cyan = (0, 185, 255, 255)
    green = (70, 205, 125, 255)

    # 左：下载箭头（朝下）
    dl_cx = round(10 * s)
    fill_rect(dl_cx - shaft_w // 2, dl_cx - shaft_w // 2 + shaft_w,
              round(7 * s), round(17 * s), cyan)
    fill_triangle_down(dl_cx, round(17 * s), round(25 * s), round(6 * s), cyan)

    # 右：上传箭头（朝上）
    ul_cx = round(22 * s)
    fill_rect(ul_cx - shaft_w // 2, ul_cx - shaft_w // 2 + shaft_w,
              round(15 * s), round(25 * s), green)
    fill_triangle_up(ul_cx, round(7 * s), round(15 * s), round(6 * s), green)

    return px


def write_ico(path, sizes=(16, 32, 48)):
    entries = []
    images = []
    offset = 6 + 16 * len(sizes)

    for s in sizes:
        px = render(s)
        # BITMAPINFOHEADER（高度 x2：XOR 位图 + AND 掩码）
        header = struct.pack('<IiiHHIIiiII', 40, s, 2 * s, 1, 32, 0, 0, 0, 0, 0, 0)
        data = bytearray()
        for y in range(s - 1, -1, -1):   # 行序自底向上
            for x in range(s):
                r, g, b, a = px[y][x]
                data += bytes((b, g, r, a))
        # AND 掩码全 0（已有 alpha 通道），每行 DWORD 对齐
        mask_row = ((s + 31) // 32) * 4
        img = header + bytes(data) + bytes(mask_row * s)
        entries.append((s, offset, len(img)))
        images.append(img)
        offset += len(img)

    out = struct.pack('<HHH', 0, 1, len(sizes))
    for (s, off, sz) in entries:
        out += struct.pack('<BBBBHHII', s, s, 0, 0, 1, 32, sz, off)
    for img in images:
        out += img

    with open(path, 'wb') as f:
        f.write(out)
    print(f'已生成 {path}（{os.path.getsize(path)} 字节，尺寸 {sizes}）')


if __name__ == '__main__':
    here = os.path.dirname(os.path.abspath(__file__))
    write_ico(os.path.join(here, '..', 'src', 'app.ico'))