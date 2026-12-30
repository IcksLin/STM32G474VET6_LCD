"""Compile the original geometric engravings into RGB565 palettes and index planes.
Only needed to change the artwork. Run from the repository root with Pillow.
"""
import argparse
from math import atan2, cos, sin, pi, hypot
from pathlib import Path
import random
import struct
from PIL import Image, ImageDraw, ImageFont

W, H, S = 144, 216, 4
ink = "#0c1128"
night = "#111535"
gold = "#f6c578"
cream = "#fff0b7"
bronze = "#b87d4e"
copper = "#885043"
cards = [
    ("XVIII", "THE MOON", "#25245e", "#17708a", "#7bebe4"),
    ("XIX", "THE SUN", "#7d213d", "#e27040", "#ffcf5f"),
    ("XVII", "THE STAR", "#382063", "#7961bd", "#83ffed"),
    ("IX", "THE HERMIT", "#0e3742", "#1b8b80", "#a7eed0"),
    ("X", "WHEEL OF FORTUNE", "#461953", "#c45865", "#ffa287"),
    ("XVI", "THE TOWER", "#1d1743", "#87345b", "#ff855d"),
    ("XI", "JUSTICE", "#421336", "#9e415a", "#ffb175"),
    ("XXI", "THE WORLD", "#12325a", "#209b97", "#95ffde"),
]
TAU = pi * 2


def xy(p):
    return tuple(round(v * S) for v in p)


def line(points, col=gold, w=.75):
    d.line(list(map(xy, points)), fill=col, width=max(1, round(S*w)), joint="curve")


def poly(points, col, edge=None, w=.6):
    d.polygon(list(map(xy, points)), fill=col)
    if edge:
        line(points + [points[0]], edge, w)


def oval(x, y, rx, ry, col=None, edge=None, w=.7):
    d.ellipse(xy((x-rx, y-ry, x+rx, y+ry)), fill=col, outline=edge, width=max(1, round(S*w)))


def dot(x, y, r, col=cream):
    oval(x, y, r, r, col)


def rect(x, y, r, b, col, edge=None, w=.8, curve=0):
    d.rounded_rectangle(xy((x, y, r, b)), round(curve*S), col, edge, max(1, round(S*w)))


def polar(x, y, r, t):
    return (x+r*cos(t), y+r*sin(t))


def star(x, y, r, n=4, col=cream, inner=.22, phase=0):
    pts = [polar(x, y, r if i % 2 == 0 else r*inner, pi*i/n-pi/2+phase) for i in range(2*n)]
    poly(pts, col)


def rays(x, y, ri, ro, n, col=gold, alt=0, w=.6):
    for i in range(n):
        t = TAU*i/n
        line([polar(x, y, ri, t), polar(x, y, ro-alt*(i % 2), t)], col, w)


def orbit(x, y, r, n, col=gold, size=.6):
    for i in range(n):
        dot(*polar(x, y, r, TAU*i/n), size, col)


def text(y, string, size, gap, col=cream):
    font = ImageFont.truetype(args.font, round(size*S))
    lengths = [font.getlength(c) for c in string]
    x = (W*S-sum(lengths)-gap*S*(len(string)-1))*.5
    for c, length in zip(string, lengths):
        d.text((x, y*S), c, font=font, fill=col, anchor='ls')
        x += length + gap*S


def mix(a, b, t):
    t = min(1, max(0, t))
    return tuple(round(int(a[i:i+2], 16)*(1-t) + int(b[i:i+2], 16)*t) for i in (1, 3, 5))


def leaf(x, y, t, size, col=gold):
    v = [polar(x, y, size, t), polar(x, y, size*.24, t+pi/2),
         polar(x, y, size, t+pi), polar(x, y, size*.24, t-pi/2)]
    poly(v, col)
    line([v[0], v[2]], ink, .4)


def border():
    rect(1.2, 1.2, 142.8, 214.8, None, cream, 1.4, 8)
    rect(4, 4, 140, 212, None, bronze, .9, 6)
    rect(6, 6, 138, 210, None, gold, .45, 5)
    for x, sx in [(7, 1), (137, -1)]:
        for y, sy in [(7, 1), (209, -1)]:
            line([(x+sx*20,y), (x+sx*11,y+sy*4), (x+sx*4,y+sy*11), (x,y+sy*20)])
            star(x+4*sx,y+4*sy,4,4,cream)
            dot(x+9*sx,y+9*sy,1,gold)
        for i in range(7):
            dot(x-2*sx, 93+5*i, .6, gold)
        star(x,108,4,4,cream)


def sky(lo, hi, glow):
    for j in range(8*S, 172*S):
        y = j/S
        c = mix(ink, lo, (y-8)/46) if y < 54 else mix(lo, hi, (y-54)/100)
        d.line((8*S, j, 136*S, j), c)
    for i in range(46, 0, -1):
        oval(72, 85, i*1.35, i*1.23, mix(lo, hi, 1-i/55))
    for i in range(123):
        x, y = rng.uniform(11,133), rng.uniform(22,143)
        if hypot(x-72,y-85) > 28:
            dot(x,y,rng.uniform(.22,.69),rng.choice([cream,glow,gold]))
    for x,y,r in [(21,54,3),(120,65,4),(30,104,3),(110,40,2.8),(118,114,3),(39,33,2.2)]:
        star(x,y,r,4,cream)
    oval(72, 85, 51, 55, None, bronze, .55)
    orbit(72, 85, 46, 80, gold, .46)


def mountain(peak, floor, tint, snow):
    rng2 = random.Random(peak)
    pts = [(6, 151)]
    for i in range(6, 143, 16):
        x = i+rng2.randint(-4,4)
        y = peak+rng2.randint(-10,8)+abs(72-abs(x-72))*.27
        pts.extend([(x, y), (x+7,y+rng2.randint(7,15))])
    poly(pts+[(140,floor),(6,floor)],tint)
    line(pts,snow,.75)
    for (x,y),(xr,yr) in zip(pts[1::2],pts[2::2]):
        poly([(x,y),(xr,yr),(x-4,yr+7),(x+1,yr-1)],mix(snow,tint,.56))


def water(y, glow):
    rect(6,y,139,172,night)
    for j in range(y,173):
        for i in range(4):
            x = rng.randrange(8,134)
            line([(x,j),(x+rng.uniform(1,15),j)],mix(glow,ink,rng.uniform(.56,.98)),.6)
        x = 72+rng.uniform(-6,6)
        r = rng.uniform(.5,11)*(1-(j-y)/40)
        line([(x-r,j),(x+r,j)],rng.choice([cream,glow,gold,bronze]),.75)


def pines():
    for sx in (-1,1):
        for x,top,h in [(60,113,61),(52,129,42),(44,142,30),(36,154,19),(56,120,47)]:
            x = 72+sx*x
            poly([(x,top),(x-h*.14,top+h),(x+h*.14,top+h)],ink)
            for i in range(10):
                yp = top+i*h*.083
                r = h*(i+2)*.016
                poly([(x,yp),(x-r,yp+h*.2),(x+r,yp+h*.2)],ink)


def crescent(x, y, r, tint):
    # Two intersecting circular arcs share the two cusps.
    a = -.58
    b = 1.15
    def point(t):
        return polar(x,y,r,t+a)
    cx,cy = polar(x,y,.66*r,a)
    r2 = hypot(point(b)[0]-cx,point(b)[1]-cy)
    b2 = atan2(sin(b),cos(b)-.66)
    outer = [point(b + (TAU-2*b)*i/72) for i in range(73)]
    inner = [polar(cx,cy,r2,TAU-b2-(TAU-2*b2)*i/72+a) for i in range(73)]
    poly(outer + inner, tint, cream, 1.0)
    line([polar(x,y,r-3,t+a) for t in [1.37+i*.054 for i in range(66)]],bronze,.65)


def moon(glow):
    rays(72,83,38,44,48,gold,3,.55)
    oval(72,83,37,37,None,gold,.85)
    crescent(72,83,32,gold)
    star(85,72,14,8,cream)
    star(85,72,6,4,glow)
    for x,y in [(70,86),(78,62),(96,84),(86,96),(64,75)]: star(x,y,2.7)
    mountain(113,173,"#214469",glow)
    mountain(125,174,"#12223e",gold)
    water(142,glow)
    pines()


def sun(glow):
    for i in range(24):
        t = i*TAU/24
        poly([polar(72,85,27,t-.075),polar(72,85,54 if i%2==0 else 43,t),
              polar(72,85,27,t+.075)],glow if i%2==0 else gold)
    rays(72,85,28,43,48,cream,7,.55)
    oval(72,85,28,28,ink,cream,1.1)
    dot(72,85,25,gold)
    dot(72,85,22,"#ffdf81")
    # Solar mask: brows, eyelids, profile and lips.
    for s in [-1,1]:
        line([(72+16*s,80),(72+12*s,77),(72+6*s,78),(72+3*s,80)],ink,1)
        line([(72+15*s,82),(72+11*s,84),(72+6*s,84),(72+4*s,82)],ink,1.2)
        for j in range(3): line([(72+(8+j*2)*s,84),(72+(8+j*2)*s,86)],bronze,.6)
    star(72,71,5,4,copper)
    line([(71,81),(69,91),(73,91)],ink,1)
    line([(65,95),(69,97),(75,97),(79,95)],copper,1.3)
    mountain(119,174,"#922c43",cream)
    mountain(130,174,"#4b1941",gold)
    water(144,glow)
    for sx in (-1,1):
        for x,y in [(51,142),(40,154),(55,165)]:
            x = 72+sx*x
            rays(x,y,3,9,14,glow,1,2)
            dot(x,y,4,ink)


def stars(glow):
    orbit(72,80,38,64,glow,.65)
    for i in range(8):
        t = TAU*i/8
        tip = polar(72,80,46 if i%2==0 else 31,t)
        for s in [-1,1]:
            poly([(72,80),tip,polar(72,80,11,t+s*pi/8)],cream if s<0 else glow,night,.45)
    star(72,80,15,8,gold)
    star(72,80,9,4,cream)
    for x,y,r in [(27,63,6),(45,43,5),(118,58,5),(42,112,5),(103,112,6),(24,100,4),(115,92,4)]:
        star(x,y,r,5,cream,.42)
    mountain(119,174,"#4d357a",glow)
    water(141,glow)
    pines()


def hermit(glow):
    crescent(43,51,14,cream)
    mountain(98,175,"#195254",glow)
    mountain(118,175,"#0f2939",gold)
    poly([(35,166),(51,147),(55,94),(51,80),(59,58),(71,48),(83,51),(91,65),(92,75),
          (81,94),(91,90),(103,94),(98,106),(86,107),(99,161)],ink,cream,1.2)
    poly([(43,161),(64,99),(61,75),(74,51),(55,68),(55,83),(57,97)],"#2e6469")
    poly([(67,80),(81,56),(92,70),(85,76),(80,89)],"#09091d",bronze)
    poly([(76,70),(86,66),(85,72),(90,74),(86,76),(80,87),(74,77)],gold)
    line([(74,67),(81,69),(86,68)],ink,1.2)
    for i in range(5): line([(51+i*7,155),(67+i*3,105),(67,95)],"#366675",.9)
    line([(48,158),(55,82)],gold,2)
    dot(55,81,3,cream)
    line([(61,87),(74,106),(101,97)],gold,1.0)
    for r in range(23,0,-1): dot(104,107,r,mix("#153a45",gold,(1-r/23)**2))
    rays(104,107,9,17,16,cream,4)
    rect(98,98,110,116,ink,cream,1)
    star(104,107,7,6,cream,.5)
    line([(98,98),(104,91),(110,98)],gold,1)
    poly([(5,172),(46,152),(63,157),(90,149),(127,171),(139,175)],night,gold)


def wheel(glow):
    rays(72,90,47,57,48,gold,6)
    for radius,col,b in [(46,ink,1.5),(42,"#692e46",1),(33,night,1.5),(30,None,.6)]:
        oval(72,90,radius,radius,col,gold,b)
    for i in range(8):
        t = TAU*i/8
        x,y = polar(72,90,37.5,t)
        star(x,y,4,4,cream)
        line([polar(72,90,9,t),polar(72,90,32,t)],gold,1.6)
        for side in [-1,1]:
            line([polar(72,90,22,t),polar(72,90,29,t+.13*side)],gold,.75)
        x,y = polar(72,90,45,t)
        dot(x,y,3,cream)
        dot(x,y,1.6,"#ed6661")
    oval(72,90,12,12,night,cream,1.5)
    star(72,90,10,8,glow,.32)
    dot(72,90,3,cream)
    for i in range(5):
        line([(72,136),(72+(i-2)*19,169)],gold,1)
    for k in [150,156,162]: star(72,k,2,4,cream)


def tower(glow):
    mountain(122,174,"#4e2956",glow)
    poly([(42,170),(56,81),(50,74),(51,63),(59,65),(59,73),(68,74),(69,64),(76,66),
          (76,75),(83,76),(84,68),(92,69),(93,82),(87,88),(94,171)],night,gold,1.4)
    poly([(70,86),(86,88),(93,169),(64,169)],"#47224a")
    for i in range(10): line([(56-i,88+7*i),(86+i*.45,92+7*i)],bronze,.5)
    for x,y in [(67,91),(77,107),(61,128),(81,143)]:
        rect(x-3,y,x+3,y+12,ink,gold,.8,3)
        line([(x,y+3),(x,y+10)],glow,2)
    bolt=[(110,26),(83,47),(90,48),(63,68),(76,65),(54,105),(91,57),(79,59),(105,39),(98,40)]
    poly(bolt,cream,glow,1.1)
    poly([(41,54),(31,42),(43,46),(43,33),(52,45),(60,37),(58,51)],gold,cream,1)
    for i in range(42):
        x,y = rng.randint(14,128),rng.randint(54,153)
        if abs(x-72)>23:
            poly([(x,y+3),(x+1,y-5),(x+3,y)],rng.choice([glow,gold]))
    for i in range(28):
        x = 7 + i*4.8
        poly([(x,173),(x+rng.uniform(0,8),rng.randrange(141,169)),(x+8,173)],rng.choice([copper,glow,bronze]))


def justice(glow):
    for i in [19,112]:
        rect(i,43,i+12,170,night,gold)
        for x in [i+3,i+6,i+9]: line([(x,46),(x,170)],bronze,.65)
        rect(i-4,45,i+16,49,ink,gold)
    rays(72,68,19,29,32,gold,7)
    oval(72,68,18,18,ink,gold,1.3)
    poly([(72,38),(77,67),(74,141),(70,141),(67,67)],cream,gold)
    poly([(72,40),(72,135),(68,66)],bronze)
    for y in [70,134]: line([(53,y),(91,y)],gold,3)
    line([(34,76),(72,69),(110,76)],gold,2)
    for x in [36,108]:
        line([(x-18,112),(x,76),(x+18,112)],cream,.85)
        line([(x,76),(x,113)],gold,.65)
        poly([(x-18,112),(x+18,112),(x+12,119),(x,123),(x-12,119)],gold,cream)
        dot(x,76,3,cream)
    dot(72,69,7,ink)
    star(72,69,6)
    line([(72,135),(72,157)],gold,4)
    star(72,155,8)


def world(glow):
    mountain(117,173,"#224761",glow)
    water(145,glow)
    oval(72,86,34,34,night,cream,1.4)
    for w in [11,22,31]:
        oval(72,86,w,33,None,"#609fa4",.6)
        oval(72,86,33,w,None,"#609fa4",.6)
    poly([(46,68),(53,61),(64,60),(67,67),(61,72),(59,76),(66,78),(72,86),(70,96),
          (62,106),(61,113),(56,101),(55,91),(49,88),(51,79),(42,75)],glow)
    poly([(80,62),(93,62),(101,72),(93,77),(93,84),(86,89),(89,97),(79,105),(75,92),
          (73,86),(80,78),(75,72)],glow)
    line([polar(72,86,34,t/10) for t in range(64)],gold,1)
    for side in [-1,1]:
        for i in range(18):
            t = .22+i*.15
            x,y=72+side*47*sin(t),87+53*cos(t)
            leaf(x,y,side*(.52-t) if side==1 else pi+t-.52,5.8)
    star(72,34,9,8)
    star(72,137,7)


def reverse():
    rect(7,7,137,209,night)
    for i in range(-200,300,16):
        for s in [-1,1]: line([(8,i),(136,i+s*128)],"#242352",.55)
    for y in [48,168]:
        oval(72,y,36,36,night,bronze,.65)
        orbit(72,y,31,38,gold,.6)
        star(72,y,24,8,gold,.26)
        star(72,y,11,8,ink,.4)
        dot(72,y,4,cream)
    for s in (-1,1):
        for z in (-1,1):
            for i in range(4):
                line([(72+s*12,108+z*91),(72+s*(54-i*4),108+z*67),
                      (72+s*(60-i*4),108+z*32),(72,108+z*4)],bronze,.65)
            star(72+s*48,108+z*59,7,4,cream)
            star(72+s*39,108+z*76,4)
    oval(72,108,53,53,ink,gold,1)
    orbit(72,108,49,64,gold)
    rays(72,108,26,45,48,bronze,8)
    star(72,108,42,8,gold,.42)
    star(72,108,32,8,night,.45)
    oval(72,108,23,23,night,cream,1)
    poly([(52,108),(61,101),(72,97),(83,101),(92,108),(83,115),(72,119),(61,115)],gold)
    dot(72,108,10,ink)
    star(72,108,8)
    for x in (13,131):
        for y in (30,73,143,186): star(x,y,4,4,gold)
    for x,r in [(0,7),(137,144)]: rect(x,0,r,216,ink)
    for y,b in [(0,7),(209,216)]: rect(0,y,144,b,ink)


def engraving(i):
    global img, d, rng
    rng = random.Random(780+i)
    img = Image.new("RGB",(W*S,H*S),ink)
    d = ImageDraw.Draw(img)
    if i == 0:
        reverse()
    else:
        roman, label, lo, hi, glow = cards[i-1]
        sky(lo,hi,glow)
        (moon,sun,stars,hermit,wheel,tower,justice,world)[i-1](glow)
        rect(0,0,8,216,ink)
        rect(136,0,144,216,ink)
        rect(0,171,144,216,ink)
        rect(46,7,98,24,ink,gold,.8,6)
        text(20.3,roman,12,1)
        for x in [36,108]: star(x,16,3.8,4,gold)
        line([(8,171),(136,171)],gold,.9)
        for x in [31,113]: star(x,199.5,2,4,bronze)
        for x in [54,90]: dot(x,199.5,1.1,gold)
        line([(34,199.5),(50,199.5)],gold,.6)
        line([(94,199.5),(110,199.5)],gold,.6)
        poly([(60,199.5),(72,198),(84,199.5),(72,201)],bronze)
        star(72,199.5,4.6,4,cream)
        text(190,label,13 if len(label)<10 else 11 if len(label)<14 else 9.4,
             1.3 if len(label)<14 else .45,cream)
    border()
    return img.resize((W,H), Image.Resampling.LANCZOS).quantize(256, dither=Image.Dither.NONE)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font",default="C:/Windows/Fonts/georgiab.ttf")
    args = parser.parse_args()
    with Path("Code/Tarot/deck.dat").open("wb") as out:
        for i in range(1+len(cards)):
            img = engraving(i)
            pal = img.getpalette()[:768]
            pal.extend([0]*(768-len(pal)))
            for r,g,b in zip(pal[::3],pal[1::3],pal[2::3]):
                out.write(struct.pack('<H',(r>>3)<<11 | (g>>2)<<5 | b>>3))
            out.write(img.tobytes())
        print(f"{len(cards)} faces + back, {out.tell()} bytes")
