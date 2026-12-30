# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare incremental and fresh checks, optionally against the previous released CLI."""
import argparse
from contextlib import ExitStack
from pathlib import Path
import json
import math
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
from build_confluence import Client, create
from meshshade_sdk import MeshShadeError


def require(ok, detail):
    if not ok:
        raise AssertionError(str(detail)[:500])


def verify(current, reference=None, project=None):
    rows = []
    with ExitStack() as stack:
        clients = [stack.enter_context(Client(str(Path(cli).resolve()))) for cli in (current,reference) if cli]
        folder = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        c = clients[0]

        def both(operation, **args):
            values = [obj.invoke(operation, **args) for obj in clients]
            require(values[0]==values[-1], operation+" differs between builds")
            return values[0]

        def check(name, exact=None, preview=None, route=None, applied=None):
            options = {}
            op = "plan.validate"
            if route:
                options["route"] = route
            if preview:
                op = "plan.preview"
                options.update(changes=preview,expected_revision=c.invoke("plan.inspect")["revision"])
            result = c.invoke(op,metrics=True,**options)
            m = result.pop("metrics")
            fresh = c.invoke(op,full=True,**options)
            require(result==fresh, name+" cached report differs from full check")
            if applied is not None:
                require(applied==result, name+" differs after publication")
            if reference:
                prev = clients[1].invoke(op,**options)
                # The old SDK can include unchanged meshes after reopening a shared template.
                # Compare diagnostics strictly and check all actual changed geometry separately.
                if preview:
                    old = {obj["id"]:obj for obj in prev.pop("changed_geometry")}
                    new = {obj["id"]:obj for obj in result["changed_geometry"]}
                    require(all(old.get(i)==v for i,v in new.items()),name+" inconsistent geometry")
                require(prev=={k:v for k,v in result.items() if k!="changed_geometry"},name+" differs from lot 7")
            if exact is not None:
                require(m["computed"]==exact and m["computed"]+m["reused"]==(1 if route else 64),(name,m))
            rows.append(dict(case=name,clear=result["clear"],**m))
            return result,m

        def edit(name, count, *changes):
            rev = c.invoke("plan.inspect")["revision"]
            args = dict(changes=changes,expected_revision=rev)
            result = c.invoke("plan.apply",metrics=True,**args)
            m = result.pop("metrics")
            require(m["computed"]==count,(name,m))
            if reference:
                require(clients[1].invoke("plan.apply",**args)==result,name+" edit differs")
            rows.append(dict(case=name,clear=result["clear"],**m))
            check(name+" / relecture",0,applied=result)
            return m

        for obj in clients:
            if project:
                obj.invoke("scene.open",path=str(Path(project).resolve()))
            else:
                create(obj)
        result,_ = check("Ouverture" if project else "Création",64 if project else 0)
        require(result["clear"],"Initial conflict")
        check("Sans modification",0)
        check("Vol isolé",0,route=result["flights"][1]["id"])
        check("Quai isolé",0,route="escale.routeT")
        for arm,kind in [("escale","T"),("chantiers","L"),("residence","T")]:
            r,m = check("Aperçu "+arm,1,[dict(id=arm+".porte"+kind,width=6)])
            require(not r["clear"] and len(r["changed_geometry"])==3 and len(m["changed"])==3 and
                    m["routes"]==[arm+".route"+kind],m)
        check("Aperçus non publiés",0)
        r,m = check("Trois bras",3,[dict(id="porteL",width=8)])
        require(len(m["changed"])==len(r["changed_geometry"])==9,m)
        check("Porte fermée",1,[dict(id="escale.porteT",open=False)])
        check("Temps de parcours",1,[dict(id="residence.routeT",seconds=85)])
        check("Convoyeur déplacé",preview=[dict(id="chantiers.lineL",offset=.2)])
        check("Portails du noyau",preview=[dict(id="core",width=66)])
        _,m = check("Altitude des vols",6,[dict(id="core",elevation=-6)])
        require(len(m["flights"])==6 and not m["changed"],m)
        edit("Variante locale",1,dict(id="chantiers.porteL",width=6))
        m = edit("Modèle commun avec exception",2,dict(id="porteL",width=8))
        require(m["routes"]==["escale.routeL","residence.routeL"] and len(m["changed"])==6,m)
        both("history.undo")
        check("Annulation",2)
        both("history.redo")
        check("Rétablissement",2)
        edit("Héritage rétabli",1,dict(id="chantiers.porteL",reset="width"))
        edit("Retour à 10 m",3,dict(id="porteL",width=10))
        edit("Plateforme indisponible",6,dict(id="lift",enabled=False))
        edit("Plateforme disponible",6,dict(id="lift",enabled=True))
        before = both("plan.inspect")
        for obj in clients:
            try:
                obj.invoke("plan.apply",expected_revision=before["revision"],
                           changes=[dict(id="porteT",width=8),dict(id="chantiers.lift",width=4)])
            except MeshShadeError as exc:
                require(exc.code=="InvalidPlan",exc)
            else:
                raise AssertionError("Invalid change accepted")
        require(before==both("plan.inspect"),"Rejected transaction changed document")
        check("Transaction refusée",0)

        oid = both("mesh.add",type="box",name="Temoin",dimensions=[.10]*3,position=[910,0,-38])["id"]
        check("Objet hors trajet",0)
        both("object.visibility",id=oid,visible=False)
        check("Masquage",0)
        both("object.transform",id=oid,position=[0,95,-38])
        r,m=check("Anneau obstrué")
        require(not r["walking"]["ring"] and m["walking"] and not m["routes"] and not m["flights"],m)
        both("object.transform",id=oid,position=[-205,34,-4.6])
        r,m=check("Anneau libéré et voie de vol obstruée")
        require(r["walking"]["clear"] and m["walking"] and len(m["flights"])==4 and not m["routes"]
                and sum(not f["clear"] for f in r["flights"])==4,m)
        both("object.transform",id=oid,position=[910,0,-38])
        r,m=check("Ancienne emprise libérée",4)
        require(r["clear"] and len(m["flights"])==4,m)
        both("mesh.array",id=oid,count=2,step=[-910,95,0])
        r,m=check("Copie sur le parcours")
        require(not r["walking"]["ring"],m)
        both("mesh.array",id=oid,count=1,step=[-910,95,0])
        r,m=check("Retrait de la copie")
        require(r["clear"],m)
        angle = math.radians(240)
        both("object.transform",id=oid,position=[330*math.cos(angle)+36.5*math.sin(angle),
             330*math.sin(angle)-36.5*math.cos(angle),-53.3],dimensions=[.006,.006,.02])
        r,m=check("Obstacle sur le bras à 240°",1)
        require(m["routes"]==["residence.routeL"] and not r["clear"],m)
        both("object.transform",id=oid,position=[4,0,-46],scale=[2,2,2])
        r,m=check("Obstacle dans le puits commun",6)
        require(not any(q["clear"] for q in r["routes"]),m)
        both("object.remove",id=oid)
        r,m=check("Obstacle retiré",6)
        require(r["clear"],m)

        for i,obj in enumerate(clients):
            path = str(folder/f"reload-{i}.meshshade")
            obj.invoke("scene.save",path=path,binary=True)
            obj.invoke("scene.open",path=path)
        check("Réouverture sans cache",64)
        check("Réouverture stabilisée",0)
        return rows


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli")
    parser.add_argument("--reference")
    parser.add_argument("--project")
    parser.add_argument("--output",type=Path)
    opt=parser.parse_args()
    cases=verify(opt.cli,opt.reference,opt.project)
    if opt.output:
        opt.output.write_text(json.dumps(dict(cases=cases,compared_to_reference=bool(opt.reference)),
                              ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
    print(len(cases),"incremental checks verified against fresh results")
