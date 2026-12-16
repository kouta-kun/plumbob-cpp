import sys
from PIL import Image, ImageChops
a, b = (Image.open(p).convert("RGB") for p in sys.argv[1:3])
d = ImageChops.difference(a, b)
m = d.convert("L").point(lambda v: 255 if v else 0)
big = d.convert("L").point(lambda v: 255 if v > 8 else 0)
n = a.width * a.height
print(a.size, b.size, "differing %.3f%%, >8 levels %.3f%%" % (100 * m.histogram()[255] / n, 100 * big.histogram()[255] / n), "bbox", big.getbbox())
d.point(lambda v: min(255, v * 8)).save(sys.argv[3])
