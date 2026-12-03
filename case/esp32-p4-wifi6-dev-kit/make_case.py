# RigDeck case for the Waveshare ESP32-P4-WIFI6-DEV-KIT (headless RigDeck), two parts: base and lid.
#   python3 make_case.py [CALLSIGN|-] [font.ttf]
# writes rigdeck-p4kit-base.stl and rigdeck-p4kit-lid-<CALL>.stl (or -plain with "-"), both in print orientation.
# Positions come from Waveshare's dimension drawing and 3D model of the board (2025-11-12). Board frame: corner
# (0,0), board top z = 0, x along the 85 mm edge (Ethernet / USB-A end at x = 85), y = 0 at the USB-C edge.
# Boxy parts are exact solids on a grid of all their coordinates (watertight); the round posts are separate tube
# shells that overlap them (slicers join overlapping shells). Needs Python 3 with numpy and Pillow.
import numpy as np, struct, sys, os
from PIL import Image, ImageDraw, ImageFont

def rect_solid(ops, extra=((),(),()), post=None):
    """ops: list of (+1/-1, (x0,x1,y0,y1,z0,z1)). Returns triangles of the union/difference, on a grid of all coords."""
    xs = sorted({round(o[1][0],4) for o in ops} | {round(o[1][1],4) for o in ops} | {round(v,4) for v in extra[0]})
    ys = sorted({round(o[1][2],4) for o in ops} | {round(o[1][3],4) for o in ops} | {round(v,4) for v in extra[1]})
    zs = sorted({round(o[1][4],4) for o in ops} | {round(o[1][5],4) for o in ops} | {round(v,4) for v in extra[2]})
    X, Y, Z = np.array(xs), np.array(ys), np.array(zs)
    occ = np.zeros((len(xs)-1, len(ys)-1, len(zs)-1), bool)
    cx, cy, cz = (X[:-1]+X[1:])/2, (Y[:-1]+Y[1:])/2, (Z[:-1]+Z[1:])/2
    for sign, (x0,x1,y0,y1,z0,z1) in ops:
        mx = (cx > x0) & (cx < x1); my = (cy > y0) & (cy < y1); mz = (cz > z0) & (cz < z1)
        m = mx[:,None,None] & my[None,:,None] & mz[None,None,:]
        occ[m] = sign > 0
    if post: post(occ, cx, cy, cz)
    tris = []
    P = np.pad(occ, 1)
    for axis in range(3):
        d = np.diff(P.astype(np.int8), axis=axis)       # +1: empty->solid going +axis (face normal -axis), -1: solid->empty
        idx = np.argwhere(d != 0)
        for i, j, k in idx:
            s = d[i, j, k]
            # face at grid plane index (i along axis) in padded coords -> real index
            if axis == 0:
                xp = X[i]; a0, a1 = Y[j-1], Y[j]; b0, b1 = Z[k-1], Z[k]
                q = [(xp,a0,b0),(xp,a1,b0),(xp,a1,b1),(xp,a0,b1)]
                n = -1 if s > 0 else 1
            elif axis == 1:
                yp = Y[j]; a0, a1 = X[i-1], X[i]; b0, b1 = Z[k-1], Z[k]
                q = [(a0,yp,b0),(a0,yp,b1),(a1,yp,b1),(a1,yp,b0)]
                n = -1 if s > 0 else 1
            else:
                zp = Z[k]; a0, a1 = X[i-1], X[i]; b0, b1 = Y[j-1], Y[j]
                q = [(a0,b0,zp),(a1,b0,zp),(a1,b1,zp),(a0,b1,zp)]
                n = -1 if s > 0 else 1
            if n < 0: q = q[::-1]
            tris += [(q[0],q[1],q[2]), (q[0],q[2],q[3])]
    return tris

def tube(cx, cy, z0, z1, ro, ri, n=48):
    a = np.linspace(0, 2*np.pi, n, endpoint=False)
    O = [(cx+ro*np.cos(t), cy+ro*np.sin(t)) for t in a]; I = [(cx+ri*np.cos(t), cy+ri*np.sin(t)) for t in a]
    T = []
    for k in range(n):
        o0, o1, i0, i1 = O[k], O[(k+1)%n], I[k], I[(k+1)%n]
        T += [((*o0,z0),(*o1,z0),(*o1,z1)), ((*o0,z0),(*o1,z1),(*o0,z1))]          # outer wall
        T += [((*i0,z0),(*i1,z1),(*i1,z0)), ((*i0,z0),(*i0,z1),(*i1,z1))]          # inner wall
        T += [((*o0,z1),(*o1,z1),(*i1,z1)), ((*o0,z1),(*i1,z1),(*i0,z1))]          # top
        T += [((*o0,z0),(*i1,z0),(*o1,z0)), ((*o0,z0),(*i0,z0),(*i1,z0))]          # bottom
    return T

def text_mask(text, font, cx, cy, height, px):
    f = ImageFont.truetype(font, 400)
    l, t, r, b = f.getbbox(text)
    img = Image.new('L', (r-l+20, b-t+20), 0)
    ImageDraw.Draw(img).text((10-l, 10-t), text, font=f, fill=255)
    a = np.array(img) > 127
    rows = np.where(a.any(1))[0]; cols = np.where(a.any(0))[0]
    a = a[rows[0]:rows[-1]+1, cols[0]:cols[-1]+1]
    scale = height / a.shape[0]
    W, H = a.shape[1]*scale, a.shape[0]*scale
    nx, ny = int(round(W/px)), int(round(H/px))
    m = np.array(Image.fromarray(a.astype(np.uint8)*255).resize((nx, ny), Image.LANCZOS)) > 127
    m = m[::-1].T                                                  # [x, y], y up
    X = cx - W/2 + np.arange(nx+1)*px; Y = cy - H/2 + np.arange(ny+1)*px
    return m, X, Y

def write_stl(path, tris, name):
    with open(path, 'wb') as f:
        f.write(name.encode()[:80].ljust(80, b' ')); f.write(struct.pack('<I', len(tris)))
        for t in tris:
            a, b, c = map(np.array, t); n = np.cross(b-a, c-a); ln = np.linalg.norm(n); n = n/ln if ln else n
            f.write(struct.pack('<12fH', *n, *a, *b, *c, 0))

def check(tris):                                                  # every edge used twice, in opposite directions
    from collections import Counter
    c = Counter()
    for t in tris:
        for e in ((t[0],t[1]),(t[1],t[2]),(t[2],t[0])):
            c[(tuple(np.round(e[0],5)), tuple(np.round(e[1],5)))] += 1
    bad = sum(1 for (a,b),v in c.items() if c.get((b,a),0) != v)
    return bad

HERE = os.path.dirname(os.path.abspath(__file__))
CALL = (sys.argv[1] if len(sys.argv) > 1 else '-').upper()
FONT = sys.argv[2] if len(sys.argv) > 2 else os.path.join(HERE, '..', '..', 'logo', 'Audiowide-Regular.ttf')
W = 2.0                                       # wall thickness
XI0, XI1, YI0, YI1 = -0.8, 85.5, -1.4, 57.0   # inner cavity (board 0..85 x 0..56.5; parts stick out to -0.29, 86.89, -0.95)
XO0, XO1, YO0, YO1 = XI0-W, XI1+W, YI0-W, YI1+W
FLOOR_TOP, FLOOR_BOT = -5.6, -7.6             # standoffs 4 mm: board bottom at -1.6; parts under the board reach -4.05
WALL_TOP = 17.0                               # tallest part (USB-A) 16.0
LID_TOP = 19.0
HOLES = [(3.5,3.5),(61.5,3.5),(3.5,52.5),(61.5,52.5)]

# ---------------- base
B = [(+1, (XO0, XO1, YO0, YO1, FLOOR_BOT, WALL_TOP)), (-1, (XI0, XI1, YI0, YI1, FLOOR_TOP, WALL_TOP+1))]
cut = lambda *b: B.append((-1, b))
# Ethernet end (x = 85.5 .. 87.5): RJ45, two stacked USB-A (open to the top: the lid closes them)
cut(XI1-0.1, XO1+0.1, 37.35, 54.25, -0.4, WALL_TOP+1)
cut(XI1-0.1, XO1+0.1, 19.05, 35.05, -0.4, WALL_TOP+1)
cut(XI1-0.1, XO1+0.1, 1.05, 17.05, -0.4, WALL_TOP+1)
# long side (y = -3.4 .. -1.4): USB-C x2 (room for the plug's moulding), power LED, audio jack
for cx in (11.41, 27.21):
    cut(cx-6.25, cx+6.25, YO0-0.1, YI0+0.1, 1.17-3.5, 1.17+3.5)
cut(18.5, 20.5, YO0-0.1, YI0+0.1, -0.6, 1.4)
cut(49.6, 57.6, YO0-0.1, YI0+0.1, -1.1, 5.9)
# SD end (x = -2.8 .. -0.8): microSD slot under the board with room for a finger, BOOT and RST pin holes
cut(XO0-0.1, XI0+0.1, 21.5, 35.8, -4.6, -0.6)
cut(XO0-0.1, XI0+0.1, 7.68, 10.68, -0.1, 2.9)
cut(XO0-0.1, XI0+0.1, 13.28, 16.28, -0.1, 2.9)
# floor vents
for i in range(8):
    y = 12.0 + i*4.4
    cut(20.0, 58.0, y, y+1.8, FLOOR_BOT-0.1, FLOOR_TOP+0.1)
base = rect_solid(B)
nb = check(base)
for hx, hy in HOLES:
    base += tube(hx, hy, FLOOR_TOP-0.3, -1.6, 2.75, 1.1)          # standoff, 2.2 mm pilot hole for M2.5 (self-tapping)

# ---------------- lid (modelled in place; printed upside down: flip in the slicer, or use the -print file)
G = 0.25
L = [(+1, (XO0, XO1, YO0, YO1, WALL_TOP, LID_TOP))]
add = lambda *b: L.append((+1, b))
cutl = lambda *b: L.append((-1, b))
LIP = 2.5; T = 1.6
add(XI0+G, XI0+G+T, YI0+G, YI1-G, WALL_TOP-LIP, WALL_TOP+0.01)               # SD end
add(XI0+G, XI1-G, YI0+G, YI0+G+T, WALL_TOP-LIP, WALL_TOP+0.01)               # long side (USB-C)
add(XI0+G, XI1-G, YI1-G-T, YI1-G, WALL_TOP-LIP, WALL_TOP+0.01)               # long side (header)
for hx, hy in HOLES:                                                          # screw wells (heads sit at 15.3)
    cutl(hx-2.6, hx+2.6, hy-2.6, hy+2.6, WALL_TOP-0.1, LID_TOP+0.1)
# vents: two rows of slots above the processor area, leaving the middle for the callsign
for i in range(10):
    x = 10.0 + i*5.0
    cutl(x, x+2.0, 40.0, 49.0, WALL_TOP-0.1, LID_TOP+0.1)
    cutl(x, x+2.0, 7.5, 13.5, WALL_TOP-0.1, LID_TOP+0.1)
add(XI1, XO1, 37.55, 54.05, 13.85, WALL_TOP+0.01)                            # closes the notch above the RJ45
add(XI1, XO1, 19.25, 34.85, 16.4, WALL_TOP+0.01)                              # ... and above each USB-A stack
add(XI1, XO1, 1.25, 16.85, 16.4, WALL_TOP+0.01)
if CALL != '-':
    mask, TX, TY = text_mask(CALL, FONT, (XO0+XO1)/2, 26.75, 11.0, 0.15)
    if TX[-1] - TX[0] > 70: sys.exit('callsign too long for the lid')
else:
    mask, TX, TY = np.zeros((1, 1), bool), np.array([0.0, 0.0]), np.array([0.0, 0.0])
ENG = 0.6
def engrave(occ, cx, cy, cz):
    ix = np.searchsorted(TX, cx) - 1; iy = np.searchsorted(TY, cy) - 1
    okx = (ix >= 0) & (ix < mask.shape[0]) & (cx > TX[0]) & (cx < TX[-1])
    oky = (iy >= 0) & (iy < mask.shape[1]) & (cy > TY[0]) & (cy < TY[-1])
    M = np.zeros((len(cx), len(cy)), bool)
    M[np.ix_(okx, oky)] = mask[np.ix_(ix[okx], iy[oky])]
    occ[:, :, cz > LID_TOP-ENG] &= ~M[:, :, None]
lid = rect_solid(L, (TX, TY, [LID_TOP-ENG]), engrave) if CALL != '-' else rect_solid(L)
nl = check(lid)
for hx, hy in HOLES:
    r = 2.75
    lid += tube(hx, hy, 0.0, 15.3, r, 1.45)                    # presses the board down; 2.9 mm clearance for M2.5
    lid += tube(hx, hy, 15.3, WALL_TOP+0.3, r, 2.6)            # well for the screw head (5.2 mm)
# print orientation: lid upside down (top face on the bed): mirror z, translate to z >= 0
flip = [tuple((p[0], -p[1] + (YO0+YO1), LID_TOP - p[2]) for p in t) for t in lid]   # rotate 180 about x
LIDNAME = 'rigdeck-p4kit-lid-%s.stl' % ('plain' if CALL == '-' else CALL.replace('/', '_'))
write_stl(LIDNAME, flip, 'RigDeck ESP32-P4-WIFI6-DEV-KIT case lid, print orientation')
base_p = [tuple((p[0], p[1], p[2]-FLOOR_BOT) for p in t) for t in base]
write_stl('rigdeck-p4kit-base.stl', base_p, 'RigDeck ESP32-P4-WIFI6-DEV-KIT case base, print orientation')
print(f'rigdeck-p4kit-base.stl: {len(base)} triangles; {LIDNAME}: {len(lid)} triangles; open edges {nb + nl}')
print(f'outside {XO1-XO0:.1f} x {YO1-YO0:.1f} x {LID_TOP-FLOOR_BOT:.1f} mm')
