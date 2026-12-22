# SPDX-License-Identifier: GPL-3.0-or-later
"""Generated fixtures. Run with the CLI under test and MESHSHADE_BLENDER."""
from io import BytesIO
import json
import math
from pathlib import Path
import struct
import tempfile

from PIL import Image
from scene_scale import cli, Client, rejected
from meshshade_exchange import read_gltf, write_glb


QUAD = dict(name="Test", positions=[[0,0,0],[1,0,0],[1,1,0],[0,1,0]],
            indices=[0,1,2,0,2,3], uv=[[0,0],[1,0],[1,1],[0,1]])
UV1 = [[.1,.2],[.4,.2],[.4,.7],[.1,.7]]
UV2 = [[-3,0],[7.5,0],[7.5,12],[-3,12]]
RGBA = [[0,.5,1,.25],[.5,.75,.3,.1],[.7,0,0,1],[1,.3,0,.2],[0,.4,.7,.33],[1,1,1,0]]


def image(doc, blob, ref):
    source = doc["textures"][ref["index"]]["source"]
    view = doc["bufferViews"][doc["images"][source]["bufferView"]]
    start = view.get("byteOffset", 0)
    return Image.open(BytesIO(blob[start:start + view["byteLength"]])).convert("RGBA")


def close(a, b, eps=1e-5):
    assert len(a) == len(b) and all(abs(x-y) <= eps for x, y in zip(a, b)), (a,b)


def topology(c):
    obj = c.invoke("mesh.create", **QUAD, corner_colors=RGBA, uv1=UV1)["id"]
    rejected(c,"mesh.create",**QUAD,colors=RGBA)
    rejected(c,"mesh.create",**QUAD,corner_colors=RGBA,colors=RGBA[:4])
    rejected(c,"mesh.create",**QUAD,mask_profile="qanga.ice.v1")
    before = c.invoke("mesh.read",id=obj)
    report = c.analyze_topology(obj, intersections=True, uv_overlaps=True)
    assert c.invoke("mesh.read",id=obj) == before
    assert report["raw"]["components"]==2
    w = report["welded"]
    assert w["components"]==1 and w["boundary_edges"]==4 and not w["uv_overlap_pairs"]
    assert w["uv_islands"]==1 and w["island_details"][0]["px_per_m"]==1024
    for op, params in [("weld",{}),("array",{"count":2}),("solidify",{}),("mirror",{}),("subdivision",{})]:
        c.invoke("modifier.add",id=obj,type=op,parameters=params)
        mesh = c.invoke("mesh.read",id=obj,evaluated=True)
        assert len(mesh["colors"]) == len(mesh["uv1"]) == len(mesh["positions"])
        if op == "weld":
            assert len(mesh["colors"])==6
        c.invoke("history.undo")
    box=c.invoke("mesh.add",type="box",dimensions=[1,1,1])["id"]
    w=c.analyze_topology(box,intersections=True)["welded"]
    assert w["closed_oriented_manifold"] and w["euler"]==2 and abs(w["signed_volume_m3"]-1)<1e-5
    original=c.invoke("mesh.read",id=box)
    c.invoke("modifier.add",id=box,type="bevel",parameters={"radius":.05,"segments":3})
    assert c.invoke("mesh.read",id=box)==original
    assert c.analyze_topology(box,evaluated=True)["welded"]["triangles"]>12
    c.invoke("history.undo")
    conflict=dict(QUAD, indices=[0,1,2,2,0,3], uv=[[0,0],[1,0],[1,1],[1,0]])
    bad=c.invoke("mesh.create",**conflict)["id"]
    w=c.analyze_topology(bad,uv_overlaps=True)["welded"]
    assert w["winding_conflicts"]==1 and w["uv_overlap_pairs"]==1
    assert w["samples"]["winding"][0]["other_face"]==1
    assert c.repair_orientation(bad)["count"]==1
    assert c.analyze_topology(bad)["welded"]["winding_conflicts"]==1
    assert c.repair_orientation(bad,apply=True)["applied"]
    assert c.analyze_topology(bad)["welded"]["winding_conflicts"]==0
    c.invoke("history.undo")
    assert c.analyze_topology(bad)["welded"]["winding_conflicts"]==1
    for x, expected in [(0, 1),(3, 0)]:
        obj=c.invoke("mesh.create",name="Contact",indices=[0,1,2,3,4,5],
                     positions=[[-1,-1,0],[1,-1,0],[0,1,0],[x,0,-1],[x,0,1],[x+.25,0,0]])["id"]
        w=c.analyze_topology(obj,intersections=True)["welded"]
        assert w["components"]==2 and len(w["component_details"][0]["contacts"])==expected
    print("Non-destructive topology, UV interiors, contacts, RGBA and UV1 modifier propagation verified",flush=True)


def projection(c, root):
    low = c.invoke("mesh.create", **QUAD)["id"]
    high = c.invoke("mesh.create", **QUAD, corner_colors=RGBA, position=[0,0,.02])["id"]
    maps = {}
    for key, pixel in dict(base_color=(31,127,222,255), orm=(47,82,117,255), mesh_maps=(111,0,30,17)).items():
        path=root/(key+".png")
        Image.new("RGBA",(4,4),pixel).save(path)
        maps[key]=str(path)
    c.invoke("material.shaderixel_textures",id=high,maps=maps)
    result=c.bake_high_to_low(high,low,root/"transfer",rays=4,resolution=64,front=.05,back=.05,
                              transfer_material=True,attach=True)
    for k,path in maps.items():
        key = "source_mesh_maps" if k=="mesh_maps" else k
        assert Image.open(result["maps"][key]).getpixel((32,32))==Image.open(path).getpixel((0,0))
    assert "vertex_colors" in result["maps"] and not Image.open(result["miss_mask"]).getbbox()
    c.invoke("object.transform",id=high,position=[.5,0,.02])
    result=c.bake_high_to_low(high,low,root/"partial",rays=4,resolution=64,front=.05,back=.05)
    assert Image.open(result["miss_mask"]).histogram()[255]==result["misses"]==2048
    print("PBR, mask reprojection and exact missed-ray coverage verified",flush=True)


def glb_roundtrip(root):
    native, source, after = root/"test.meshshade", root/"source.glb", root/"after.glb"
    with Client(str(cli)) as c:
        assert c.invoke("scene.exchange_info")["available"]
        obj=c.invoke("mesh.create",**QUAD,uv1=UV1,uv2=UV2,corner_colors=RGBA,
                     corner_normals=[[0,0,1]]*3+[[0,.6,.8]]*3,
                     materials=[dict(name="Same"),dict(name="Same")],face_materials=[0,1])["id"]
        for slot in (0,1):
            c.invoke("material.shaderixel_textures",id=obj,slot=slot,maps={
                "normal":str(root/"mesh_maps.png"),"base_color":str(root/"base_color.png"),
                "orm":str(root/"orm.png"),"directx_normal":True})
        info=c.invoke("scene.export_file",path=str(source))
        assert info["exchange"]["images"]==3 and info["exchange"]["directx_conversions"]==2
    doc,data=read_gltf(source)
    assert len(doc["materials"])==2 and len(doc["meshes"][0]["primitives"])==2
    assert image(doc,data,doc["materials"][0]["normalTexture"]).getpixel((0,0))==(111,255,30,17)
    assert Image.open(root/"mesh_maps.png").getpixel((0,0))==(111,0,30,17)
    for p in doc["meshes"][0]["primitives"]:
        assert {"TANGENT","COLOR_0","TEXCOORD_0","TEXCOORD_1","TEXCOORD_2"} <= p["attributes"].keys()
    # Independent AO supplied externally, shared across slots. Duplicate names must not alias slot parameters.
    Image.new("L",(9,3),78).save(root/"own ao.png")
    doc["images"].append({"uri":"own%20ao.png"})
    doc["samplers"]=[{"magFilter":9728,"wrapS":33071}]
    doc["textures"].append({"source":3,"sampler":0})
    doc["extensionsUsed"]=["KHR_texture_transform","KHR_materials_clearcoat","KHR_materials_iridescence"]
    for i,mat in enumerate(doc["materials"]):
        mat["occlusionTexture"]={"index":len(doc["textures"])-1,"strength":.76,"texCoord":1}
        mat["normalTexture"]["scale"]=.75
        mat["extensions"]={"KHR_materials_clearcoat":{"clearcoatFactor":.13},
                           "KHR_materials_iridescence":{"iridescenceFactor":.19}}
        mat["pbrMetallicRoughness"]["roughnessFactor"]=.2+.4*i
        mat["pbrMetallicRoughness"]["baseColorTexture"]["extensions"]={"KHR_texture_transform":{"offset":[.3,.1]}}
        mat["name"]="Same"
    write_glb(source,doc,data)
    with Client(str(cli)) as c:
        info=c.invoke("scene.import_file",path=str(source))
        assert info["exchange"]["images"]==4
        c.invoke("scene.save",path=str(native))
    (root/"own ao.png").unlink()
    source.unlink()
    assert len(list(native.with_suffix(".assets").iterdir()))==4
    assert json.loads(native.read_bytes())["version"]==11
    with Client(str(cli)) as c:
        c.invoke("scene.open",path=str(native))
        obj=c.invoke("scene.inspect")["objects"][0]
        assert obj["material_count"]==2 and obj["material"]["textures_ready"]
        mesh=c.invoke("mesh.read",id=obj["id"])
        for j,index in enumerate(mesh["indices"]):
            close(mesh["colors"][index],RGBA[j],1/255)
            close(mesh["uv1"][index],UV1[QUAD["indices"][j]])
            close(mesh["uv2"][index],UV2[QUAD["indices"][j]])
        c.invoke("modifier.add",id=obj["id"],type="weld")
        result=c.invoke("scene.export_file",path=str(after))
        assert not result["exchange"]["directx_conversions"]
    restored,blob=read_gltf(after)
    assert len(restored["images"])==4
    for i,mat in enumerate(restored["materials"]):
        pbr=mat["pbrMetallicRoughness"]
        assert abs(pbr["roughnessFactor"]-(.2+.4*i)) < 1e-6
        assert "KHR_texture_transform" in pbr["baseColorTexture"]["extensions"]
        assert mat["extensions"]==doc["materials"][i]["extensions"]
        assert mat["normalTexture"]["scale"]==.75
        ao=mat["occlusionTexture"]
        assert ao["strength"]==.76 and ao["texCoord"]==1
        assert restored["samplers"][restored["textures"][ao["index"]]["sampler"]]["wrapS"]==33071
        assert image(restored,blob,ao).getpixel((0,0))[0]==78
        assert image(restored,blob,mat["normalTexture"]).getpixel((0,0))==(111,255,30,17)
    print("GLB shared images, external AO, sampler, material slots, normal direction, tangents and attributes verified",flush=True)


def assembly_and_masks(root):
    fbx,glb=root/"kit.fbx",root/"ice.glb"
    with Client(str(cli)) as c:
        obj = c.ice_mesh("Ice",[[0,0,0],[6.4,0,0],[0,2,1]],[0,1,2],[[0,0,1]]*3,
                         [.5,.3,.8],[40,160,640],materials=[dict(name="Surface")],uv=[[0,0],[1,0],[0,1]])
        c.socket(obj,"Join","Panel",[0,1,0],[1,0,0],polarity="plug")
        c.invoke("scene.export_file",path=str(glb))
        c.invoke("scene.export_file",path=str(fbx),ucx=[dict(centre=[0,0,0],size=[1,1,1])])
    doc,_=read_gltf(glb)
    mat=doc["materials"][0]
    assert mat["alphaMode"]=="OPAQUE" and mat["extras"]["spanCm"]==640
    assert mat["extras"]["maskSource"]=="COLOR_0" and mat["extras"]["alphaUsage"]=="data"
    assert b"SOCKET_Ice_Join" in fbx.read_bytes() and b"UCX_Ice_00" in fbx.read_bytes()
    for path in (glb,fbx,fbx):
        with Client(str(cli)) as c:
            r=c.invoke("scene.import_file",path=str(path))
            assert r["imported"]==1
            shape=c.invoke("mesh.read",id=r["selected"])
            close(shape["colors"][shape["indices"][0]],[.5,1,0,.25],1/255)
            if path==fbx:
                assert r["exchange"]["ucx"]==1
                s=c.sockets(r["selected"])[0]
                assert s["type"]=="Panel" and s["name"]=="Join" and s["polarity"]=="plug"
                path.with_suffix(".meshshade.json").unlink(missing_ok=True)
    print("Opaque ice masks, FBX socket nodes with and without manifest, and UCX verified",flush=True)


if __name__=="__main__":
    with tempfile.TemporaryDirectory() as work:
        root=Path(work)
        with Client(str(cli)) as client:
            topology(client)
            projection(client,root)
        glb_roundtrip(root)
        assembly_and_masks(root)
