# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a continuous secondary skin from the Plan 08 frame stations, in metres."""
import argparse
from collections import defaultdict
import json
from math import cos, radians, sin
from pathlib import Path
import shutil

# Centreline to starboard, roof to keel. Last two frames follow the swept bow.
FRAMES = [
    [[114,34,14],[114,36,13],[114,57,-8],[114,61,-12],[114,61,-16],[114,57,-16.5],[114,57,-23],[114,59,-24],[114,59,-38],[114,60,-39],[114,58,-47],[114,53,-53],[114,35,-58],[114,34,-61]],
    [[135,34,15],[135,36,14],[135,60,-8],[135,64,-12],[135,64,-16],[135,60,-16.5],[135,60,-23],[135,62,-24],[135,62,-38],[135,63,-39],[135,61,-47],[135,56,-53],[135,39,-61],[135,38,-64]],
    [[151,34,15],[151,36,14],[151,60,-8],[151,64,-12],[151,64,-16],[151,60,-16.5],[151,60,-23],[151,62,-24],[151,62,-38],[151,63,-39],[151,61,-47],[151,56,-53],[151,39,-61],[151,38,-64]],
    [[161,40,20],[161,42,19],[161,70,-3],[161,74,-7],[161,74,-11],[161,70,-11.5],[161,70,-18],[161,72,-19],[161,72,-38],[161,73,-39],[161,71,-47],[161,66,-53],[161,42,-65],[161,41,-68]],
    [[201,40,20],[201,42,19],[201,70,-3],[201,74,-7],[201,74,-11],[201,70,-11.5],[201,70,-18],[201,72,-19],[201,72,-38],[201,73,-39],[201,71,-47],[201,66,-53],[201,42,-65],[201,41,-68]],
    [[213,37,19],[213,39,18],[213,66,1],[213,70,-3],[213,70,-7],[213,66,-7.5],[213,66,-14],[213,68,-15],[213,68,-38],[213,69,-39],[213,67,-47],[213,62,-53],[213,39,-62],[213,38,-65]],
    [[267,37,19],[267,39,18],[267,66,1],[267,70,-3],[267,70,-7],[267,66,-7.5],[267,66,-14],[267,68,-15],[267,68,-38],[267,69,-39],[267,67,-47],[267,62,-53],[267,39,-62],[267,38,-65]],
    [[280,32,14],[280,34,13],[280,61,2],[280,65,-2],[280,65,-6],[280,61,-6.5],[280,61,-13],[280,63,-14],[280,63,-38],[280,64,-39],[280,62,-47],[280,57,-53],[280,33,-57],[280,32,-60]],
    [[317,32,14],[317,34,13],[317,61,2],[317,65,-2],[317,65,-6],[317,61,-6.5],[317,61,-13],[317,63,-14],[317,63,-38],[317,64,-39],[317,62,-47],[317,57,-53],[317,33,-57],[317,32,-60]],
    [[340,34,16],[340,36,15],[340,65,0],[340,69,-4],[340,69,-8],[340,65,-8.5],[340,65,-15],[340,67,-16],[340,67,-38],[340,68,-39],[340,66,-47],[340,61,-53],[340,41,-63],[340,40,-66]],
    [[375,34,16],[375,36,15],[375,65,0],[375,69,-4],[375,69,-8],[375,65,-8.5],[375,65,-15],[375,67,-16],[375,67,-38],[375,68,-39],[375,66,-47],[375,61,-53],[375,41,-63],[375,40,-66]],
    [[391,30,22],[391,32,21],[391,69,-5],[391,73,-9],[391,73,-13],[391,69,-13.5],[391,69,-20],[391,71,-21],[391,71,-38],[391,72,-39],[391,70,-47],[391,65,-53],[391,39,-67],[391,38,-70]],
    [[455,30,22],[455,32,21],[455,69,-5],[455,73,-9],[455,73,-13],[455,69,-13.5],[455,69,-20],[455,71,-21],[455,71,-38],[455,72,-39],[455,70,-47],[455,65,-53],[455,39,-67],[455,38,-70]],
    [[474,29,21],[474,31,20],[474,72,-8],[474,76,-12],[474,76,-16],[474,72,-16.5],[474,72,-23],[474,74,-24],[474,74,-38],[474,75,-39],[474,73,-47],[474,68,-53],[474,35,-70],[474,34,-73]],
    [[494,29,21],[494,31,20],[494,72,-8],[494,76,-12],[494,76,-16],[494,72,-16.5],[494,72,-23],[494,74,-24],[494,74,-38],[494,75,-39],[494,73,-47],[494,68,-53],[494,35,-70],[494,34,-73]],
    [[521,29,18],[522,32,16],[519,53,-2],[516,64,-9],[516,65,-13],[515,64,-14],[515,64,-19],[515,65,-20],[512,62,-36],[512,63,-37],[510,56,-47],[509,48,-51],[505,28,-69],[504,27,-73]],
    [[533,28,13],[534,30,11],[540,38,1],[546,46,-4],[548,47,-9],[546,46,-10],[545,46,-16],[547,47,-17],[539,42,-36],[541,43,-37],[536,39,-44],[530,34,-47],[518,23,-68],[515,22,-73]]
]
DOCKS = [(5, 8, 88, 38, 78, -54, 'Transit'), (9, 13, 112, 46, 84, -57, 'Fret lourd')]


def links(seq):
    return zip(seq, seq[1:] + seq[:1])


def skin(source):
    ids = {(v['name'], round(v['yaw']) % 360): k for k, v in source.items() if v['kind']=='hull'}
    nodes, faces, ports, samples = {}, [], [], []
    roots = []

    def node(x, y, z):
        a = radians(angle)
        p = tuple(round(v, 6) for v in (x*cos(a)-y*sin(a), x*sin(a)+y*cos(a), z))
        return nodes.setdefault(p, len(nodes))

    def face(name, *points):
        key = ids[name, 0 if name.startswith('Centre') else angle]
        for j in range(1, len(points)-1):
            faces.append([key, points[0], points[j], points[j+1]])

    def join(name, a, b):
        # Zipper two open chains with unlike sampling, keeping every boundary vertex.
        i = j = 0
        while i+1 < len(a) or j+1 < len(b):
            if j+1 == len(b) or (i+1 < len(a) and (i+1)*(len(b)-1) <= (j+1)*(len(a)-1)):
                face(name, a[i], b[j], a[i+1])
                i += 1
            else:
                face(name, a[i], b[j], b[j+1])
                j += 1

    def sample(label, x, y, z):
        a = radians(angle)
        samples.append([label, x*cos(a)-y*sin(a), x*sin(a)+y*cos(a), z])

    def cross(frame, k):
        x, y, z = frame[k]
        return [node(x, y*j/3, z) for j in range(-3,4)]

    def sides(frame):
        return [[node(x, sign*y, z) for x,y,z in frame] for sign in (-1,1)]

    for angle in range(0,360,60):
        if angle % 120 == 0:
            rows = [[(x-.25 if i==16 else x, y-.3, z+(.16 if k==13 else -.16 if k==0 else 0))
                     for k,(x,y,z) in enumerate(frame)] for i,frame in enumerate(FRAMES)]
            rows[0][:2] = [(114,34,32),(114,38,28)]
            roots.append((cross(rows[0],0),cross(rows[0],13),*sides(rows[0])))
            profiles = [sides(row) for row in rows]
            for i,(before,after) in enumerate(zip(rows,rows[1:])):
                for sign,letter in enumerate("GD"):
                    name = f"Peau {i+1:02} {letter}"
                    a,b = profiles[i][sign], profiles[i+1][sign]
                    for k in range(13):
                        if sign and 1<=k<12 and any(lo<=i<hi for lo,hi,*_ in DOCKS):
                            continue
                        face(name,a[k],b[k],b[k+1],a[k+1])
                    for k,part in [(0,'Dos'),(13,'Fond' if i<14 else 'Dos')]:
                        a,b = cross(before,k),cross(after,k)
                        for j in range(3*sign,3*sign+3):
                            face(f"{part} {i+1:02} {letter}",a[j],a[j+1],b[j+1],b[j])
            for k in range(13):
                join(f"Proue niveau {min(11,max(1,k)):02}",cross(rows[-1],k),cross(rows[-1],k+1))
            for lo,hi,width,height,y,bottom,label in DOCKS:
                left,right = rows[lo][0][0],rows[hi][0][0]
                mid = (left+right)/2
                radius,top = width/2+1.5,bottom+height+4
                x1,x2 = mid-radius,mid+radius
                portal = [node(x,y-.65,z) for x,z in [(x1+4,top),(x2-4,top),(x2,top-4),
                    (x2,bottom+1.35),(x2-1.35,bottom),(x1+1.35,bottom),(x1,bottom+1.35),(x1,top-4)]]
                ports.append([f"{label} {angle}",portal])
                outer = [[p[1][1] for p in profiles[lo:hi+1]],profiles[hi][1][1:13],
                         [p[1][12] for p in reversed(profiles[lo:hi+1])],profiles[lo][1][1:13][::-1]]
                rim = [node(x,y-1,z) for x,z in [(left+.4,top+5),(right-.4,top+5),
                                                   (right-.4,bottom-3),(left+.4,bottom-3)]]
                for j,(a,b) in enumerate(links(rim)):
                    join(f"Bras {label} Raccord",outer[j],[a,b])
                    t = 2*j
                    name = f"Bras {label} Encadrement"
                    face(name,a,b,portal[t+1],portal[t])
                    face(name,b,portal[t+1],portal[(t+2)%8])
                sample(f"{label} {angle}", mid, y-15, bottom+10)
            sample(f"Bras {angle}",202,0,3)
            sample(f"Proue {angle}",498,2,3)
        else:
            zs = [34,31,26,21,17,12,6,0,-6,-12,-20,-28,-42,-56]
            root = [(118, min(58,46+min(k,13-k)*4), z) for k,z in enumerate(zs)]
            a,b = sides(root)
            upper,lower = cross(root,0),cross(root,13)
            roots.append((upper,lower,a,b))
            portal = [node(154.5,y,z) for y,z in [(-47,20.45),(47,20.45),(51,16.9),
                                                 (51,-26.5),(-51,-26.5),(-51,16.9)]]
            ports.append([f"Portique {angle}",portal])
            join('Portique Toiture',upper,portal[:2])
            join('Portique Plancher',lower,[portal[4],portal[3]])
            for side,letter,chain in [(a,'Gauche',[0,5,4]),(b,'Droit',[1,2,3])]:
                # Break the two fans at the sill and lintel heights. A long
                # diagonal drawn to the keel would cut into the clear width.
                name = 'Portique Contrefort '+letter
                top,shoulder,sill = [portal[j] for j in chain]
                join(name,side[:5],[top])
                face(name,side[4],top,shoulder)
                join(name,side[4:11],[shoulder])
                face(name,side[10],shoulder,sill)
                join(name,side[10:],[sill])
            sample(f"Portique {angle}",128,0,1)

    angle = 0
    xyz = list(nodes)
    for current,nxt in links(roots):
        # Match heights, not indices. The two shoulders have their inflection
        # points at different heights and an index zipper folds back on itself.
        a,b = current[3],nxt[2]
        i = j = 0
        while i+1<len(a) or j+1<len(b):
            if j+1==len(b) or (i+1<len(a) and xyz[a[i+1]][2]>=xyz[b[j+1]][2]):
                face("Centre Volume commun Charpente",a[i],b[j],a[i+1])
                i += 1
            else:
                face("Centre Volume commun Charpente",a[i],b[j],b[j+1])
                j += 1
    for k in (0,1):
        chain = [n for row in roots for n in row[k]]
        rings = [(40,67),(44,66.6),(46,63.6),(53,63.6),(57,58.8),(63,55.6),(69,55.6),
                 (73,43.6),(78,42.6),(82,50.6),(89,50.6),(92,51.6),(95,40.6),(98.7,37.6)] if not k else [(-61.2,70)]
        for z,radius in rings:
            name = 'Centre Fond du noyau' if k else f"Centre Controle {1+(z>53)+(z>69)+(z>89)}"
            ring = [node(radius*cos(radians((i-3)*360/len(chain))),radius*sin(radians((i-3)*360/len(chain))),z)
                    for i in range(len(chain))]
            for (a,b),(c,d) in zip(links(chain),links(ring)):
                face(name,a,b,d,c)
            chain = ring
        tip = node(0,0,rings[-1][0])
        for a,b in links(chain):
            face(name,a,b,tip)
    sample("Noyau",31,8,2)
    sample("Vigie",28,2,84)

    edges = defaultdict(list)
    for i,(_,a,b,c) in enumerate(faces):
        for u,v in links([a,b,c]):
            edges[min(u,v),max(u,v)].append((i,u<v))
    assert {e for e,hits in edges.items() if len(hits)!=2} == {
        (min(a,b),max(a,b)) for _,loop in ports for a,b in links(loop)}
    # Reverse the first face on the port shoulder to point outwards.
    flips, todo = {0:True},[0]
    while todo:
        i = todo.pop()
        for u,v in links(faces[i][1:]):
            for j,d in edges[min(u,v),max(u,v)]:
                if i==j:
                    continue
                flip = flips[i] ^ (d==(u<v))
                if j not in flips:
                    flips[j] = flip
                    todo.append(j)
                assert flips[j]==flip
    assert len(flips)==len(faces)
    for i,flip in flips.items():
        f = faces[i]
        if flip:
            f[1],f[2] = f[2],f[1]
        source[f[0]]['lining'] = 'sealed'
    used = sorted({v for f in faces for v in f[1:]})
    remap = {v:i for i,v in enumerate(used)}
    points = list(nodes)
    return dict(points=[points[i] for i in used],
                faces=[[k,remap[a],remap[b],remap[c]] for k,a,b,c in faces],
                ports=[[k,[remap[i] for i in loop]] for k,loop in ports], samples=samples)


def build(project, dest):
    data = json.loads(project.read_text(encoding="utf-8"))
    env = data["walk_layout"]["building"]["envelope"]
    if data["version"]!=24 or env["edits"] or dest.exists():
        raise ValueError("Expected the reference lot 19 project and a new destination")
    env['seal'] = skin(env['source'])
    data["version"] = 25
    data["revision"] += 1
    dest.parent.mkdir(parents=True,exist_ok=True)
    shutil.copyfile(project.with_suffix('.walk'),dest.with_suffix('.walk'))
    shutil.copytree(project.with_suffix('.assets'),dest.with_suffix('.assets'),dirs_exist_ok=True)
    dest.write_text(json.dumps(data,ensure_ascii=False,separators=(',',':')),encoding='utf-8')
    print({k:len(v) for k,v in env['seal'].items()})


if __name__=="__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('source',type=Path)
    cli.add_argument('dest',type=Path)
    args = cli.parse_args()
    build(args.source,args.dest)
