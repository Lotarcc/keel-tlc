"""film.py <folder> <out.jpg> [from] [to] [count] [columns]: a sheet of pictures taken by record.ps1. from and to in seconds before the last one."""
import os, sys
from PIL import Image, ImageDraw
folder, out, *rest = sys.argv[1:]; a, b, n, cols = [float(x) for x in rest] + [15, 0, 20, 5][len(rest):]
t = sorted(int(f[:-4]) for f in os.listdir(folder) if f.endswith('.jpg')); end = t[-1]; t = [x for x in t if end - a * 1000 <= x <= end - b * 1000]; n = min(int(n), len(t)); cols = int(cols)
t = [t[round(i * (len(t) - 1) / max(1, n - 1))] for i in range(n)]; im = [Image.open(f'{folder}/{x}.jpg') for x in t]; w, h = im[0].size; k = min(1, 2560 / cols / w); w, h = int(w * k), int(h * k)
s = Image.new('RGB', (w * cols, h * -(-n // cols)))
for i, (x, p) in enumerate(zip(t, im)):
    p = p.resize((w, h)); d = ImageDraw.Draw(p); d.rectangle((w - 150, 0, w, 16), fill='black'); d.text((w - 146, 2), f'{(x - end) / 1000:.2f} s  {x % 1000000}', fill='yellow'); s.paste(p, (i % cols * w, i // cols * h))
s.save(out, quality=85); print(n, 'pictures', (t[-1] - t[0]) / 1000, 's')
