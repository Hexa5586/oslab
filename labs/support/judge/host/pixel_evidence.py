"""按行对比 QEMU 已保存的 P6 截图，报告第一个不同的像素。"""
from course_catalog import load


def expected_row(pattern, colors, width, height, y):
    """每个元素是 RGB 三字节。补边时重复最后一列或最后一行。"""
    kind = pattern["kind"]
    if kind == "solid":
        return colors[0] * width
    if kind == "checker":
        cell = pattern["cell"]
        return b"".join(colors[(x // cell + y // cell) % 2] for x in range(width))
    if kind == "columns":
        return b"".join(colors[min(x, len(colors) - 1)] for x in range(width))
    if kind == "rows":
        return colors[min(y, len(colors) - 1)] * width
    if kind == "border":
        top, bottom, left, right, inside = colors
        if y == 0:
            return top * width
        if y == height - 1:
            return bottom * width
        return left + inside * (width - 2) + right
    raise ValueError(f"没有登记图案算法 {kind}")


def verify_pixels(path, event):
    head, separator, pixels = path.read_bytes().partition(b"\n255\n")
    tokens = b" ".join(line for line in head.splitlines() if not line.startswith(b"#")).split()
    if not separator or len(tokens) != 3 or tokens[0] != b"P6":
        raise ValueError("无法读取截图的 P6 文件头")
    width, height = map(int, tokens[1:])
    if (width, height) != (event["width"], event["height"]):
        raise ValueError(f"截图应为 {event['width']}×{event['height']}，实际为 {width}×{height}")
    stride = width * 3
    if len(pixels) != stride * height:
        raise ValueError(f"截图应有 {stride * height} 字节 RGB 数据，实际有 {len(pixels)} 字节")
    pattern = load()["pixel_patterns"].get(event["pattern"])
    if pattern is None:
        raise ValueError(f"没有登记图案 {event['pattern']}")
    colors = [bytes(rgb) for rgb in pattern["colors"]]
    for y in range(height):
        expected = expected_row(pattern, colors, width, height, y)
        actual = pixels[y * stride:(y + 1) * stride]
        if actual == expected:
            continue
        for start in range(0, stride, 3):
            want = tuple(expected[start:start + 3])
            got = tuple(actual[start:start + 3])
            if want != got:
                raise ValueError(f"像素 ({start // 3}, {y}) 的 RGB 应为 {want}，实际为 {got}")
