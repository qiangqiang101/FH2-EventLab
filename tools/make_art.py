"""EventLab's two tile pictures, square for their square tiles (nothing stretched): python tools/make_art.py <eventlab-tile src> <my-events src>
Writes assets/tile_eventlab.png and assets/tile_myevents.png, 512 x 512 (EventLab.dll carries them; art.cpp)."""
import sys
from PIL import Image

def square(src, out, x0=None):
    im = Image.open(src).convert('RGB')
    w, h = im.size
    s = min(w, h)
    left = (w - s) // 2 if x0 is None else x0
    top = (h - s) // 2
    im.crop((left, top, left + s, top + s)).resize((512, 512), Image.LANCZOS).save(out)
    print(out, (w, h), '-> square from', (left, top), s)

square(sys.argv[1], 'assets/tile_eventlab.png')
square(sys.argv[2], 'assets/tile_myevents.png', x0=380)   # the truck and the festival's arch
