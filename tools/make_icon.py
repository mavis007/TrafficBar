# 生成 TrafficBar 图标：蓝色圆角底 + 白色鲸鱼 + 递增柱状图
from PIL import Image, ImageDraw

S = 1024
BLUE = (47, 111, 224, 255)
WHITE = (255, 255, 255, 255)

img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)

d.rounded_rectangle([24, 24, S - 24, S - 24], radius=224, fill=BLUE)

# ---------------- 鲸鱼 ----------------
# 身体
d.ellipse([250, 196, 672, 508], fill=WHITE)
# 燕子尾：根部接身体右侧，末端上下分叉
d.polygon([(656, 336), (808, 236), (748, 352), (808, 468), (656, 368)], fill=WHITE)
# 眼睛
d.ellipse([330, 262, 384, 316], fill=BLUE)

# ---------------- 柱状图 ----------------
bar_w = 110
gap = 46
heights = [150, 222, 294]
base_y = 838
total_w = bar_w * 3 + gap * 2
start_x = (S - total_w) // 2
for i, h in enumerate(heights):
    x0 = start_x + i * (bar_w + gap)
    d.rounded_rectangle([x0, base_y - h, x0 + bar_w, base_y], radius=28, fill=WHITE)

img.save(r"E:\OneDrive\DSH-workspace\TrafficBar-Cpp\docs\icon_draft.png")

sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]
ico_path = r"E:\OneDrive\DSH-workspace\TrafficBar-Cpp\res\trafficbar.ico"
img.save(ico_path, format="ICO", sizes=sizes)
img.resize((256, 256), Image.LANCZOS).save(
    r"E:\OneDrive\DSH-workspace\TrafficBar-Cpp\docs\icon_256.png")
print("done")
