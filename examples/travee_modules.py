# SPDX-License-Identifier: GPL-3.0-or-later
"""Varenne / Escale. All coordinates in the bay frame, Z up, face towards -Y."""
from math import cos, sin, tau

# Linear RGB, metal fraction and roughness. Assign slots in order of first use.
SURFACES = {
    "Ivoire": ((.76,.70,.55),.09,.61), "Cerame": ((.92,.86,.72),.08,.46),
    "Mastic": ((.48,.46,.39),.11,.68), "Basalte": ((.047,.071,.089),.50,.43),
    "Acier": ((.22,.30,.34),.73,.32), "Nickel": ((.54,.59,.56),.78,.24),
    "Joint": ((.014,.021,.027),.02,.81), "Safran": ((.98,.38,.018),.28,.37),
    "Usure": ((.49,.42,.29),.72,.23), "Suie": ((.133,.14,.12),.04,.93),
    "Signal": ((.15,.84,.72),.10,.28), "Arret": ((.82,.05,.024),.16,.41),
    "Beton": ((.29,.32,.32),.06,.81), "Air": ((.09,.37,.38),.53,.39),
    "Obstacle": ((.82,.27,.11),.06,.54), "Mobile": ((.13,.65,.56),.23,.42)
}


def local(point, pivot):
    return [round(a-b, 7) for a,b in zip(point,pivot)]


class Module:
    def __init__(self, name, pivot, source, motion=None):
        self.name = "SM_T17_" + name
        self.source, self.pivot, self.motion = source, pivot, motion
        self.positions, self.indices, self.uv, self.faces, self.materials = [], [], [], [], []
        self.boxes, self.sockets, self.design = [], [], []
        self.repeat = None

    def block(self, pos, size, design=True):
        self.boxes.append(dict(centre=local(pos,self.pivot), size=list(size)))
        if design:
            self.design.append((pos,size))
        return self

    def socket(self, name, kind, pos, normal):
        up = [0,1,0] if normal[2] else [0,0,1]
        self.sockets.append(dict(name=name,kind=kind,position=local(pos,self.pivot),normal=normal,up=up))

    def face(self, points, mat):
        if mat not in self.materials:
            self.materials.append(mat)
        base = len(self.positions)
        a,b,c = points[:3]
        u,v = local(b,a),local(c,a)
        n = [u[i-2]*v[i-1]-v[i-2]*u[i-1] for i in range(3)]
        i = max(range(3),key=lambda k:abs(n[k]))
        for point in points:
            self.positions.append(local(point,self.pivot))
            self.uv.append([point[i-2]*.5,point[i-1]*.5])
        for k in range(1,len(points)-1):
            self.indices.extend((base,base+k,base+k+1))
            self.faces.append(self.materials.index(mat))

    def prism(self, pos, axis, depth, ring, mat):
        ends = []
        for sign in (-1,1):
            end = []
            for u,v in ring:
                p = list(pos)
                p[axis-2] += u
                p[axis-1] += v
                p[axis] += sign*depth/2
                end.append(p)
            ends.append(end)
        a,b = ends
        self.face(a[::-1],mat)
        self.face(b,mat)
        for i in range(len(a)):
            self.face([a[i-1],a[i],b[i],b[i-1]],mat)

    def box(self, pos, size, mat, chamfer=0., axis=1):
        a,b = size[axis-2]/2,size[axis-1]/2
        d = min(chamfer,a*.8,b*.8)
        ring = [(-a,-b),(a,-b),(a,b),(-a,b)]
        if d:
            ring = [(-a+d,-b),(a-d,-b),(a,-b+d),(a,b-d),
                    (a-d,b),(-a+d,b),(-a,b-d),(-a,-b+d)]
        self.prism(pos,axis,size[axis],ring,mat)

    def tube(self, pos, axis, length, radius, mat, n=16):
        self.prism(pos,axis,length,[(radius*cos(tau*i/n),radius*sin(tau*i/n)) for i in range(n)],mat)

    def mesh(self):
        slots = [dict(name=name,color=SURFACES[name][0],metallic=SURFACES[name][1],
                      roughness=SURFACES[name][2]) for name in self.materials]
        return dict(name=self.name, position=self.pivot, positions=self.positions, indices=self.indices,
                    uv=self.uv, materials=slots, face_materials=self.faces)

    def proxy(self, collision):
        part = Module(self.name[7:], self.pivot, self.source, self.motion)
        part.sockets = self.sockets
        if collision:
            for b in self.boxes:
                pos = [a+x for a,x in zip(self.pivot,b["centre"])]
                part.box(pos,b["size"],"Mobile" if self.motion else "Obstacle")
        else:
            for pos,size in self.design:
                part.box(pos,size,"Acier" if self.motion else "Mastic")
        return part


def jamb(s):
    p = Module("Ouest" if s<0 else "Est",(s*5,0,0),"escale.murT.frame")
    p.block((s*6.5,0,6),(3,.4,12))
    p.block((s*5.26,-.37,2.7),(.52,.34,5.4),False)
    p.block((s*5.2,.36,5.5),(.4,.32,11),False)
    p.box((s*6.5,0,6),(3,.4,12),"Basalte")
    for x,w in [(6.13,1.14),(7.35,1.25)]:
        for z,h in [(1.47,2.4),(4.1,2.75),(6.74,2.44),(9.98,3.98)]:
            p.box((s*x,-.23,z),(w,.06,h),"Ivoire" if x<7 else "Mastic",.065)
    p.box((s*5.2,.36,5.5),(.4,.32,11),"Acier")
    p.box((s*5.26,-.37,2.7),(.52,.34,5.4),"Basalte",.055)
    p.box((s*5.06,-.55,2.7),(.12,.04,5.32),"Nickel")
    for i in range(6):
        z=.45+.9*i
        p.box((s*5.32,-.565,z),(.32,.05,.867),"Acier" if i in (0,1,5) else "Basalte",.035)
        p.box((s*5.32,-.605,z),(.23,.03,.68),"Safran",.035)
        for dz in (-.38,.38):
            p.tube((s*5.32,-.608,z+dz),1,.04,.031,"Nickel",6)
    p.box((s*6.55,-.345,.15),(2.83,.17,.3),"Basalte",.035)
    p.block((s*6.62,-.32,.15),(2.7,.24,.3),False)
    p.socket("Linteau","Cadre",(s*5,0,5.4),[-s,0,0])
    p.socket("Voisin","Panneau",(s*8,0,0),[s,0,0])
    p.socket("Semelle","Ancre",(s*6.5,0,0),[0,0,-1])
    if s==1:
        p.block((6.15,-.395,1.32),(.69,.27,1.09),False)
        p.box((6.15,-.39,1.32),(.69,.26,1.09),"Basalte",.09)
        p.box((6.15,-.53,1.47),(.56,.03,.55),"Acier",.055)
        p.box((6.15,-.56,1.54),(.43,.035,.28),"Joint",.025)
        for i in range(3):
            p.box((6.1-i*.03,-.584,1.61-.066*i),(.28-i*.06,.015,.022),"Signal")
        for i,m in enumerate(["Arret","Nickel","Signal"]):
            p.tube((5.98+.17*i,-.56,1),1,.109,.064,m)
        p.socket("Pupitre","Service",(6.15,-.61,1.32),[0,-1,0])
    else:
        p.box((-6.15,-.29,1.52),(.93,.08,1.64),"Basalte",.06)
        for z in (1,1.25,1.5,1.75,2):
            p.box((-6.15,-.36,z),(.72,.1,.10),"Nickel",.026)
    return p


def lintel():
    p = Module("Linteau",(0,0,5.4),"escale.murT")
    p.block((0,0,8.7),(10,.4,6.6)).block((0,-.405,5.84),(11,.41,.88),False)
    p.box((0,0,8.7),(10,.4,6.6),"Basalte")
    for i in range(5):
        for j in range(2):
            p.box((4-2*i,-.233,7.63+j*2.9),(1.975,.066,2.855),"Ivoire",.085)
    p.box((0,-.405,5.84),(11,.41,.88),"Basalte",.18)
    p.box((0,-.62,5.47),(10.1,.04,.085),"Nickel")
    for s in (-1,1):
        p.socket("Assise"+("G" if s<0 else "D"),"Cadre",(s*5,0,5.4),[s,0,0])
        p.box((s*3.71,-.63,5.89),(3.36,.055,.32),"Acier",.075)
        for i in range(4):
            p.box((s*(2.5+.796*i),-.68,5.89),(.696,.06,.12),"Signal",.055)
        for i in range(7):
            p.box((s*(.87+.149*i),-.64,5.9),(.082,.07,.35),"Safran",.018)
    p.box((0,-.645,5.91),(1.34,.08,.7),"Safran",.12)
    for x,z,w,h in [(-.24,5.91,.094,.48),(-.31,6.11,.1,.09),(-.24,5.70,.27,.078),(.19,6.11,.36,.09)]:
        p.box((x,-.697,z),(w,.027,h),"Joint")
    p.prism((.22,-.697,5.86),1,.027,[(-.20,-.14),(.20,.05),(.20,.144),(-.20,-.04)],"Joint")
    return p


def shutter():
    p = Module("Rideau",(0,.4,5.53),"escale.murT.shutter",dict(axis=[0,0,1],travel_m=5.41))
    p.block((0,.4,8.17),(9.96,.16,5.28))
    p.box((0,.4,8.17),(9.96,.09,5.28),"Joint")
    for i in range(12):
        p.box((0,.4,5.75+.44*i),(9.95,.16,.418),"Safran" if i==0 else "Acier",.036)
    p.socket("Axe","Translation",(0,.4,5.53),[0,0,1])
    return p


def neighbour(s):
    x = s*16
    p = Module("T16" if s<0 else "T18",(s*8,0,0),"escale.murT")
    p.block((x,0,6),(16,.4,12))
    p.box((x,0,6),(16,.4,12),"Basalte")
    p.socket("Seuil","Panneau",(s*8,0,0),[-s,0,0])
    for i in range(4):
        u=x-6+4*i
        for z,h in [(1.4,2.1),(4.34,3.68),(9.11,5.78)]:
            p.box((u,-.24,z),(3.96,.08,h),"Ivoire" if i%2 else "Cerame",.086)
        p.box((u,-.30,2.61),(3.96,.06,.105),"Mastic")
        if s>0:
            p.box((u,-.33,1.49),(3.22,.11,1.5),"Mastic",.13)
            p.box((u,-.39,1.49),(3.10,.044,1.38),"Ivoire",.10)
            p.box((u-1.22,-.426,1.58),(.12,.06,.4),"Acier",.026)
    p.block((x,-.32,.17),(16,.24,.34),False)
    p.box((x,-.32,.17),(16,.24,.34),"Basalte")
    return p


def ventilation():
    p = Module("Air",(-8,-.4,3.8),"escale.murT")
    for x,w in [(-6.9,1.35),(-16,3.2)]:
        p.block((x,-.55,3.85),(w,.54,1.58))
        p.box((x,-.55,3.85),(w,.54,1.58),"Acier",.14)
        p.box((x,-.84,3.86),(w-.2,.09,1.36),"Suie",.13)
        for k in range(8):
            p.box((x,-.91,3.35+.146*k),(w-.32,.126,.055),"Nickel" if k>2 else "Acier",.023)
        for side in (-1,1):
            p.box((x+side*(w*.5-.064),-.83,3.84),(.046,.06,1.13),"Safran")
    for z,r,mat in [(3.54,.12,"Air"),(4.10,.19,"Nickel")]:
        p.tube((-10.9875,-.63,z),0,6.825,r,mat,20)
        p.block((-10.9875,-.63,z),(6.825,r*2,r*2),False)
        for x in [-14.28,-12,-9,-7.70]:
            p.tube((x,-.63,z),0,.136,r+.034,"Basalte")
            p.tube((x-.04,-.63,z),0,.033,r+.041,"Safran")
    for x in (-12,-9):
        p.box((x,-.389,3.84),(.13,.25,1.23),"Basalte")
        p.box((x,-.58,3.26),(.17,.61,.09),"Acier")
    p.socket("Extraction","Air",(-16,-.82,3.85),[0,-1,0])
    return p


def floor(x):
    p = Module("Sol"+str(17+x//16),(x,0,0),"escale.Tri-T")
    p.block((x,-6,-.225),(16,28.4,.45))
    p.box((x,-6,-.24),(16,28.4,.42),"Basalte")
    for j in range(10):
        y=-18.78+2.84*j
        for k in range(4):
            p.box((x-6+4*k,y,-.015),(3.989,2.83,.03),"Beton" if (k+j)%4 else "Acier",.052,2)
    if x==0:
        for s in (-1,1):
            p.socket("Ancre"+str(s+1),"Ancre",(s*6.5,0,0),[0,0,1])
            p.box((s*4.08,-6,.002),(.13,28.4,.004),"Safran")
            for j in range(14):
                p.box((s*4.84,7-2*j,.003),(.071,1.22,.006),"Cerame")
            for k in range(13):
                p.box((s*(4.17+.052*(k%6)),-2.62+.294*k,.006),(.016,.143+.042*(k%4),.004),"Usure")
    return p


def ceiling(x):
    p = Module("Plafond"+str(17+x//16),(x,0,12),"escale.murT")
    p.block((x,-2,12.15),(16,6,.3))
    p.box((x,-2,12.15),(16,6,.3),"Basalte")
    for k in range(4):
        u=x-6+4*k
        p.box((u,-2.65,11.925),(3.88,4.62,.15),"Mastic",.16,2)
        p.box((u,-4,11.809),(2.81,.42,.082),"Cerame",.12,2)
    p.socket("Joint","Panneau",(x,0,12),[0,0,-1])
    return p


def bed():
    p = Module("Table",(0,0,0),"escale.crossT+escale.receiveT")
    p.block((0,-6,.05),(7.9,28.4,.10))
    p.box((0,-6,.01),(7.9,28.4,.02),"Joint")
    for s in (-1,1):
        p.box((s*3.79,-6,.05),(.32,28.4,.10),"Acier")
        p.box((s*3.9,-6,.101),(.051,28.4,.002),"Safran")
        for i in range(28):
            p.box((s*3.78,7.7-i,.102),(.113,.65,.004),"Basalte" if i%4 else "Safran")
    for k,y in enumerate((-17.82,0,6)):
        p.socket(("Table","Porte","Depot")[k],"Fret",(0,y,.10),[0,1,0])
    return p


def roller():
    p = Module("Galet",(0,-20,.06),"escale.crossT+escale.receiveT",
               dict(axis=[1,0,0],rotation="free",collision_owner="SM_T17_Table"))
    p.tube(p.pivot,0,7.26,.04,"Nickel")
    for s in (-1,1):
        p.tube((s*3.56,-20,.06),0,.132,.04,"Acier")
    p.repeat = dict(count=32,step=[0,.9,0])
    p.socket("Axe","Rotation",(3.63,-20,.06),[1,0,0])
    return p


def modules():
    return [jamb(-1),jamb(1),lintel(),shutter(),neighbour(-1),neighbour(1),ventilation(),
            *[floor(x) for x in (-16,0,16)],*[ceiling(x) for x in (-16,0,16)],bed(),roller()]
