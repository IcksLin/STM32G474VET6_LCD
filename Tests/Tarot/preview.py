"""Package the native test's RGB565 frames for viewing. Requires Pillow."""
from pathlib import Path
from PIL import Image

out = Path("build")
w, h = 280, 240
frames = []
with (out/"frames.rgb565").open("rb") as f:
    for _ in range(158):
        frames.append(Image.frombytes("RGB",(w,h),f.read(w*h*2),"raw","BGR;16"))
    assert not f.read(1)
contact = Image.new("RGB",(4*w,2*h))
for i in range(8):
    contact.paste(frames[i],((i%4)*w,(i//4)*h))
contact.save(out/"tarot.png")
frames[8].save(out/"tarot.gif", save_all=True, append_images=frames[9:], duration=40, loop=0,
               optimize=False)
print("build/tarot.png, build/tarot.gif")
