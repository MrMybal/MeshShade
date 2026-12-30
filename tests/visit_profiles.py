# SPDX-License-Identifier: GPL-3.0-or-later
"""Check freeform hull edits against actual triangles and complete rebuilds."""
import argparse
from pathlib import Path
from copy import deepcopy
import json
import shutil
from visit_levels import Client, MeshShadeError, visit_fixture, edit, operation, click, key, search
from visit_walls import WALL, DOOR, CLOSED, wall

SPINE=[[0,0,0],[.5,2,2],[1,0,0]]
PROFILE=[[0,0],[.5,1.2],[1,0]]
TWIST=[[0,0,0],[.5,0,2],[1,0,0]]
SKIN=dict(id="hull.0428",spine=SPINE,profile=PROFILE)
CURVED=dict(WALL,spine=SPINE,profile=PROFILE)
POINTS=[[220,0,0],[218,0,0],[220,3,0],[219,3,0],[218.5,3,0],[220,4,0],[217,0,0],[220,0,10],[532,0,0],[533,0,0],[534,0,0],[535,0,0],[536,0,0],[537,0,0],[538,0,0],[539,0,0],[540,0,0],[541,0,0],[545,0,0]] + [[547,0,0],[548,0,0],[218,0,10]]
FACES=[[220.125,0,1.8],[218.125,0,1.8],[216.925,0,1.8],[219.125,3,1.8],
       [217.925,3,1.8],[219.125,0,1.8],[220.125,3,1.8],[220.125,0,.03],
       [539.5,0,1.6],[537.3,0,1.6],[547.3,0,1.6],[218.125,0,11.8]]


def probe(t):
    return [dict(frame=t,visit_probe=dict(compare=True,points=POINTS,walls=FACES,slabs=POINTS))]


def check(app,project,dest):
    with visit_fixture(app,project,dest) as (sample,replay,network,records,networks,before):
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(project))
            env=client.invoke("walk.envelope")
            assert len(env["items"])==2313 and all(not v["spine"] and not v["profile"] for v in env["items"].values())
            hull=client.invoke("walk.envelope",kind="hull")["items"]
            assert len(hull)==627 and sum(len(v["parts"]) for v in hull.values())==938
            assert hull["hull.0428"]["frame"]["axis"]==1 and hull["hull.0428"]["frame"]["deck"]=="deck.14"
            decks=client.invoke("walk.structure")["items"]
            ground=decks["deck.14"]["contours"]
            forward=deepcopy(ground)
            for i in [4,5]:
                forward[0][i][0]+=10
            invalid=[dict(profile=[[0,0]]),dict(spine=[[0,0,0],[.5,1,1],[.3,0,0],[1,0,0]]),
                     dict(profile=[[0,0],[.501,1],[.502,0],[1,0]]),dict(spine=[[0,0],[1,1]]),
                     dict(profile=[[.2,0],[1,1]]),dict(profile=[[0,0],[.9,0]]),dict(profile=[[0,0],[1,-61]]),
                     dict(profile=[[i/24,0] for i in range(25)]),dict(frame={}),dict(openings=[dict(DOOR,height=20)]),
                     dict(openings=[DOOR,DOOR]),dict(openings=[dict(DOOR,width=20)],sy=.1)]
            for bad in invalid:
                try:
                    client.invoke("walk.wall",changes=[CURVED,dict(id=SKIN["id"],**bad)],expected_revision=env["revision"])
                except MeshShadeError:
                    assert client.invoke("walk.envelope")==env
                else:
                    raise AssertionError(bad)
            # Original references and unrelated modules must remain immutable.
            client.invoke("walk.wall",changes=[SKIN],expected_revision=env["revision"])
            result=client.invoke("walk.envelope")
            assert result["items"]["hull.0429"]==hull["hull.0429"]
            assert result["items"]["hull.0428"]["frame"]==hull["hull.0428"]["frame"]

        network("CloisonCourbe",[CURVED],[21,16,231,330],"walk.wall")
        network("ProuePercee",[dict(SKIN,openings=[DOOR])],[21,16,231,330],"walk.wall")
        events=search("cafe")+probe(14)+wall(16,CURVED)+probe(18)
        events+=wall(20,dict(id="sas",openings=[]))+probe(22)+wall(25,dict(id="sas",profile=[]))+probe(28)
        events+=wall(30,dict(id="sas",openings=[DOOR]))+probe(32)+wall(35,dict(id="sas",spine=[]))+probe(37)
        orig,opened,closed,lengthwise,again,flat=replay("Panneau",events)
        assert not any(orig["walls"][:8]) and opened["walls"][4] and not opened["walls"][2]
        assert closed["walls"][2] and not closed["samples"][1] and opened["samples"][1]
        assert closed["left"]>opened["left"] and closed["sync"]["rerouted"]
        assert lengthwise["walls"][1] and lengthwise["walls"][3] and not lengthwise["walls"][2]
        assert again["samples"][1] and not again["walls"][1] and flat["walls"][6]
        assert flat["left"]<opened["left"] and not flat["sync"]["building"].get("profiles")
        # A horizontal displacement can differ between the foot and the crown.
        twist=wall(3,dict(WALL,spine=TWIST,openings=[]))+probe(6)
        twist+=wall(8,dict(id="sas",profile=PROFILE))+probe(11)+operation(13,"history.undo")+probe(16)
        twisted,shaped,back=replay("Vrillage",twist)
        assert twisted["walls"][5] and twisted["walls"][7] and not twisted["walls"][0]
        assert shaped["walls"]!=twisted["walls"] and back["walls"]==twisted["walls"]

        # Move the floor while a cut is present in all materials of the original prow.
        bow=probe(2)+wall(4,SKIN)+probe(7)+wall(9,dict(id=SKIN["id"],openings=[DOOR]))+probe(12)
        bow+=edit(14,dict(id="deck.14",contours=forward))+probe(17)
        bow+=wall(19,dict(id=SKIN["id"],openings=[CLOSED]))+probe(22)
        initial,bent,cut,advanced,sealed=replay("ProfilProue",bow)
        def info(row):
            return row["sync"]["building"]["profiles"][SKIN["id"]]
        assert set(info(bent)["triangles"])=={"630","631","632"}
        assert initial["walls"][8] and not bent["walls"][8] and bent["walls"][9]
        assert not cut["walls"][9] and not advanced["walls"][10] and sealed["walls"][10]
        assert info(advanced)["mount_shift"]==[10,0] and info(advanced)["openings"][0]["offset"]==2
        assert not bent["samples"][13] and cut["samples"][13]
        assert advanced["samples"][19] and not sealed["samples"][19]
        for i in ["630","631","632"]:
            def center(r):
                return r["sync"]["building"]["modules"][i]["now"][0]
            assert abs(center(advanced)-center(cut)-10)<.001

        # F6 translates and rotates an added deck, including its curved wall.
        level=dict(id="annexe",type="level",z=10,x=220,y=0,width=26,depth=16,name="Annexe")
        upper=edit(3,level)+wall(6,dict(WALL,level="annexe",spine=SPINE,openings=[]))+probe(9)
        upper+=edit(12,dict(id="annexe",x=224,y=6,yaw=90))+probe(15)+operation(17,"history.undo")+probe(20)
        upstairs,rotated,recovered=replay("ProfilEtage",upper)
        assert not upstairs["samples"][21] and upstairs["samples"][1] and upstairs["walls"][11]
        assert rotated["samples"][21] and rotated["sync"]["levels"]==[10]
        desc=rotated["sync"]["building"]["walls"]["sas"]
        assert desc["a"]==[230,6] and desc["b"]==[218,6]
        assert recovered["samples"]==upstairs["samples"] and recovered["walls"]==upstairs["walls"]

        # A curved barrier across the deck diverts the guide to another level.
        gate=dict(WALL,kind="facade",a=[220,-31],b=[220,31],spine=SPINE)
        route=search("cafe")+wall(15,gate)+probe(18)+wall(21,dict(id="sas",openings=[CLOSED]))+probe(24)
        route+=wall(26,dict(id="sas",openings=[DOOR]))+probe(30)
        direct,via,restored=replay("BaieCintree",route)
        assert direct["leg"]==restored["leg"]==-1 and via["leg"]>=0 and not via["blocked"]
        assert restored["left"]==direct["left"] and restored["sync"]["rerouted"]

        # Drag, add a point, edit the vertical profile, then undo and redo in F8.
        ui=search("cafe")+key(16,"walls")+click(21,1115,218)+click(28,1145,600)+probe(35)
        ui+=[dict(frame=37,mouse=[526,263]),dict(frame=39,left=True),
             dict(frame=42,mouse=[526,190]),dict(frame=45,left=False)]+probe(48)
        ui+=click(50,1116,256)+probe(57)+click(60,1340,104)+click(67,1101,303)+probe(74)
        ui+=click(76,1104,342)+probe(83)+click(85,1300,342)+probe(92)
        editor,dragged,inserted,arched,undone,redone=replay("Courbes",ui)
        assert editor["profile_open"] and editor["wall_selected"]=="wall.1"
        def curves(row):
            return row["sync"]["building"]["profiles"]["wall.1"]
        assert abs(curves(dragged)["spine"][1][0]-.5)<.002 and curves(dragged)["spine"][1][1:]==[1,1]
        assert len(curves(inserted)["spine"])==4 and inserted["knot"]==2
        assert arched["curve"]==2 and len(curves(arched)["profile"])==9
        assert curves(undone)==curves(inserted) and curves(redone)==curves(arched)
        assert undone["samples"]==inserted["samples"] and redone["samples"]==arched["samples"]

        # Select a named component from the native hull list, cut a port, and bend only the crown.
        pick=key(2,"walls")+click(7,1322,81)+click(13,1115,148)+click(19,1166,185)
        pick+=[dict(frame=26,text="0428")]+click(29,1140,214)+click(36,1306,435)+probe(43)
        pick+=click(45,1160,615)+click(52,1052,140)+click(59,1210,104)+click(66,1099,303)+probe(73)
        pierced,curved=replay("CoqueLibre",pick)
        assert pierced["wall_selected"]=="hull.0428" and not pierced["walls"][8]
        assert curved["profile_open"] and curved["curve"]==1
        assert info(curved)["spine"][4]==[.5,0,1.5] and info(curved)["openings"][0]["open"]

        shutil.copyfile(project,sample)
        shutil.copytree(project.with_suffix(".assets"),sample.with_suffix(".assets"),dirs_exist_ok=True)
        save=search("cafe")+wall(16,CURVED,dict(SKIN,openings=[DOOR]))+edit(20,dict(id="deck.14",contours=forward))+probe(24)
        save+=[dict(frame=27,ctrl=True,key="save"),dict(frame=29,ctrl=False,key="save",down=False)]
        written,=replay("ProfilSauve",save,95,sample)
        doc=json.loads(sample.read_text("utf8"))
        assert doc["version"]==json.loads(project.read_text("utf8"))["version"]
        assert doc["walk_layout"]["building"]["envelope"]["edits"]["sas"]["profile"]==PROFILE
        loaded,=replay("ProfilRouvert",search("cafe")+probe(16),use=sample)
        for k in ["samples","walls","slabs","left","destination"]:
            assert loaded[k]==written[k]
        assert loaded["sync"]["building"]==written["sync"]["building"]

    info_out=dict(scenarios=len(records),checks=sum(map(len,records.values())),
                  comparisons=sum("identical_masks" in v for rows in records.values() for v in rows),
                  invalid_edits=len(invalid),project_unchanged=True,points=POINTS,faces=FACES,
                  networks=networks,results=records)
    (dest/"profils.json").write_text(json.dumps(info_out,ensure_ascii=False,indent=2),"utf8")
    print("Validated",info_out["scenarios"],info_out["checks"],info_out["comparisons"])


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app",type=Path)
    parser.add_argument("project",type=Path)
    parser.add_argument("output",type=Path)
    args=parser.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.output.resolve())
