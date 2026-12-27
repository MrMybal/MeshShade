# SPDX-License-Identifier: GPL-3.0-or-later
"""One-shot engine process. Exit after each stage to release native GPU allocations."""
import json
import os
from pathlib import Path
import struct
import sys
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
import reconstruction_components as rc


def picture(path):
    from PIL import Image, ImageOps
    with Image.open(path) as source:
        if source.width * source.height > 64_000_000:
            raise ValueError("Reference exceeds 64 megapixels")
        return ImageOps.exif_transpose(source).convert("RGBA")


def segment(args, out):
    import numpy as np
    from PIL import Image
    image = picture(args["input"])
    w,h = image.size
    crop = args.get("crop",[0,0,1,1])
    bounds = [round(n*v) for n,v in zip((w,h,w,h),crop)]
    if not (0<=bounds[0]<bounds[2]<=w and 0<=bounds[1]<bounds[3]<=h):
        raise ValueError("Use left, top, right, bottom between 0 and 1")
    image = image.crop(bounds)
    if args.get("method","u2net")=="u2net":
        import onnxruntime as ort
        model=rc.folder("segmentation")/"u2netp.onnx"
        sess=ort.InferenceSession(str(model),providers=["CPUExecutionProvider"])
        rgb=np.asarray(image.convert("RGB").resize((320,320)),np.float32)
        rgb/=max(1.,float(rgb.max()))
        rgb=(rgb-np.array([.485,.456,.406],np.float32))/np.array([.229,.224,.225],np.float32)
        pred=sess.run(None,{sess.get_inputs()[0].name:rgb.transpose(2,0,1)[None]})[0][0,0]
        if not np.isfinite(pred).all() or np.ptp(pred)<1e-6:
            raise ValueError("No confident subject. Supply a cutout or a tighter crop.")
        mask=Image.fromarray(((pred-pred.min())*255/np.ptp(pred)).astype("uint8")).resize(image.size)
        image.putalpha(Image.fromarray(np.minimum(np.asarray(mask),np.asarray(image.getchannel("A")))))
    if not image.getbbox():
        raise ValueError("Empty alpha mask")
    image.save(out/"subject.png")
    image.getchannel("A").save(out/"mask.png")
    return dict(output="subject.png",mask="mask.png",source_dimensions=[w,h],crop_pixels=bounds)


def surface(v, f, size, out):
    import numpy as np
    if (v.ndim!=2 or f.ndim!=2 or v.shape[1]!=3 or f.shape[1]!=3 or
            not len(v) or not len(f) or f.dtype.kind not in "iu" or v.dtype.kind!="f" or
            40*len(v)+12*len(f)>1024**3 or not np.isfinite(v).all() or f.min()<0 or f.max()>=len(v)):
        raise ValueError("Invalid or oversized decoded triangles")
    span=float(np.ptp(v,axis=0).max())
    if not 0<span<float("inf") or not .0001<=size<=10000:
        raise ValueError("Invalid source extent or target size")
    # Keep the original frame and coordinates in dual.npz, scale only the editable copy.
    scale=size/span
    positions=np.array(v,dtype="<f4",order="C",copy=True)
    offset=np.array([0,0,-positions[:,2].min()],dtype="<f4")
    positions+=offset
    positions*=scale
    with (out/"surface.msf").open("xb") as file:
        file.write(struct.pack("<4sIII",b"MSF1",1,len(v),len(f)))
        positions.tofile(file)
        np.ascontiguousarray(f,dtype="<u4").tofile(file)
    return dict(output="surface.msf",vertices=len(v),triangles=len(f),scale=scale,
                offset_before_scale=offset.tolist(),up_axis="Z",unit="m",material_state="not_sampled")


def resume(args,out,plan):
    import numpy as np
    with zipfile.ZipFile(args["input"]) as archive:
        if sum(i.file_size for i in archive.infolist())>min(1024**3,plan["ram_budget_mb"]*rc.MIB//5):
            raise MemoryError("Checkpoint exceeds safe decoding budget")
        for key in ("v.npy","f.npy"):
            with archive.open(key) as data:
                version=np.lib.format.read_magic(data)
                header=np.lib.format.read_array_header_1_0 if version==(1,0) else np.lib.format.read_array_header_2_0
                shape,_,dtype=header(data)
                if (len(shape)!=2 or shape[1]!=3 or dtype.kind not in "ifu" or
                        shape[0]*3*dtype.itemsize>archive.getinfo(key).file_size):
                    raise ValueError("Invalid array header")
    with np.load(args["input"],allow_pickle=False) as arrays:
        return surface(arrays["v"],arrays["f"],args.get("size_m",1.),out)


def embedded_mesh(path,plan):
    import trimesh
    with Path(path).open("rb") as stream:
        magic,version,size,length,kind=struct.unpack("<4sIII4s",stream.read(20))
        if (magic,version,kind)!=(b"glTF",2,b"JSON") or length>32*rc.MIB or size!=os.fstat(stream.fileno()).st_size:
            raise ValueError("Invalid binary glTF")
        if size*8>plan["ram_budget_mb"]*rc.MIB:
            raise MemoryError("Not enough available RAM for this GLB")
        doc=json.loads(stream.read(length))
        if any("uri" in entry for key in ("images","buffers") for entry in doc.get(key,[])):
            raise ValueError("Embed all GLB resources before processing")
        stream.seek(0)
        return trimesh.load(stream,file_type="glb",force="mesh",process=False)


def authored_normals(v,f,normal):
    """Whether the normals differ from the area-weighted ones that MeshShade computes."""
    import numpy as np
    p=v[f].astype(np.float64)
    area=np.repeat(np.cross(p[:,1]-p[:,0],p[:,2]-p[:,0]),3,axis=0)
    plain=np.column_stack([np.bincount(f.ravel(),area[:,i],len(v)) for i in range(3)])
    length=np.linalg.norm(plain,axis=1)*np.linalg.norm(normal,axis=1)
    valid=length>1e-20
    return bool(((plain*normal).sum(1)[valid]<np.cos(np.radians(.5))*length[valid]).any())


def unpack_asset(args,out,plan):
    """Keep triangle order and split vertices. Only static, untransformed GLB meshes."""
    import numpy as np
    from meshshade_exchange import read_gltf,take_relief
    path=Path(args["input"])
    if path.suffix.lower()!=".glb" or path.stat().st_size*6>plan["ram_budget_mb"]*rc.MIB:
        raise ValueError("Expected an embedded GLB within the RAM budget")
    doc,blob=read_gltf(path)
    nodes=doc.get("nodes",[])
    if (len(doc["meshes"])!=1 or len(doc["meshes"][0]["primitives"])!=1 or
            [n["mesh"] for n in nodes if "mesh" in n]!=[0] or doc.get("animations") or
            any(k in node for node in nodes for k in ("matrix","rotation","translation","scale","skin"))):
        raise ValueError("Inspect one static, untransformed mesh at a time")
    prim=doc["meshes"][0]["primitives"][0]
    if prim.get("mode",4)!=4 or prim.get("targets"):
        raise ValueError("Requires static triangles")
    def item(key,n):
        if type(n)!=int or not 0<=n<len(doc[key]):
            raise ValueError("Invalid "+key+" index")
        return doc[key][n]
    def chunk(n):
        view=item("bufferViews",n)
        i=view.get("byteOffset",0)
        j=i+view["byteLength"]
        if i<0 or j<=i or j>len(blob) or view.get("buffer")!=0:
            raise ValueError("Invalid buffer view")
        return memoryview(blob)[i:j],view
    def array(n,kind):
        a=item("accessors",n)
        if a["type"]!=kind or "sparse" in a or not 0<a["count"]<=90000000:
            raise ValueError("Unsupported accessor")
        unit=np.dtype({5121:"u1",5123:"<u2",5125:"<u4",5126:"<f4"}[a["componentType"]])
        cols={"VEC3":3,"VEC2":2,"SCALAR":1}[kind]
        if (cols>1)!=(unit.kind=="f"):
            raise ValueError("Use float attributes and unsigned triangle indices")
        data,view=chunk(a["bufferView"])
        stride=view.get("byteStride",cols*unit.itemsize)
        if stride<cols*unit.itemsize:
            raise ValueError("Invalid stride")
        return np.ndarray((a["count"],cols),unit,data,offset=a.get("byteOffset",0),strides=(stride,unit.itemsize))
    attrs=prim["attributes"]
    v=array(attrs["POSITION"],"VEC3")
    f=array(prim["indices"],"SCALAR").reshape(-1,3) if "indices" in prim else np.arange(len(v)).reshape(-1,3)
    uv=array(attrs["TEXCOORD_0"],"VEC2") if "TEXCOORD_0" in attrs else None
    if (40*len(v)+12*len(f)>1024**3 or f.max()>=len(v) or not np.isfinite(v).all() or
            (uv is not None and (len(uv)!=len(v) or not np.isfinite(uv).all()))):
        raise ValueError("Invalid surface data")
    normal=array(attrs["NORMAL"],"VEC3") if "NORMAL" in attrs else None
    if normal is not None:
        if len(normal)!=len(v) or not np.isfinite(normal).all():
            raise ValueError("Invalid normals")
        if not authored_normals(v,f,normal):
            normal=None
    with (out/"asset.msf").open("xb") as file:
        # Version 1 is the bare surface. Add 1 for UV0 and 2 for authored normals.
        file.write(struct.pack("<4sIII",b"MSF1",1+(uv is not None)+2*(normal is not None),len(v),len(f)))
        xyz=v[:,[0,2,1]].copy()
        xyz[:,1]*=-1
        xyz.tofile(file)
        f.astype("<u4",copy=False).tofile(file)
        if uv is not None:
            st=uv.copy()
            st[:,1]=1-st[:,1]
            st.tofile(file)
        if normal is not None:
            xyz=normal[:,[0,2,1]].copy()
            xyz[:,1]*=-1
            xyz.tofile(file)
    maps={}
    surface=dict(color=[1,1,1],metallic=1,roughness=1)
    if args.get("maps",False) and "material" in prim:
        material=item("materials",prim["material"])
        pbr=material.get("pbrMetallicRoughness",{})
        rgba=pbr.get("baseColorFactor",[1]*4)
        if material.get("extensions") or "COLOR_0" in attrs or "TEXCOORD_1" in attrs:
            raise ValueError("Use full scene import for material extensions, vertex colour or UV1")
        relief=take_relief(material)
        meta={k:material[k] for k in ("alphaMode","alphaCutoff","doubleSided","emissiveFactor","extras") if k in material}
        meta.update(alpha=rgba[3],bindings={})
        surface.update(color=rgba[:3],metallic=pbr.get("metallicFactor",1),roughness=pbr.get("roughnessFactor",1),
                       gltf=meta,name=material.get("name",""))
        for group,key,name in [(material.get("pbrMetallicRoughness",{}),"baseColorTexture","base_color"),
                               (material.get("pbrMetallicRoughness",{}),"metallicRoughnessTexture","orm"),
                               (material,"normalTexture","normal"),(material,"emissiveTexture","emissive"),
                               (material,"occlusionTexture","occlusion")]:
            if key not in group:
                continue
            binding=group[key]
            if binding.get("texCoord",0) or binding.get("extensions"):
                raise ValueError("Only untransformed UV0 bindings are supported")
            texture=item("textures",binding["index"])
            info={k:binding[k] for k in ("texCoord","scale","strength") if k in binding}
            if "sampler" in texture:
                info["sampler"]=item("samplers",texture["sampler"])
            meta["bindings"][name]=info
            source=texture["source"]
            image=item("images",source)
            if image.get("mimeType")!="image/png":
                raise ValueError("Only embedded PNG maps can be edited directly")
            dest=out/(name+".png")
            dest.write_bytes(chunk(image["bufferView"])[0])
            maps[name]=str(dest)
        if relief:
            image=item("images",item("textures",relief["texture"])["source"])
            if image.get("mimeType")=="image/png":
                dest=out/"height.png"
                dest.write_bytes(chunk(image["bufferView"])[0])
                maps["height"]=str(dest)
                surface["parallax"]={k:relief[k] for k in ("depth","min_steps","max_steps") if k in relief}
        if "orm" in maps and "occlusionTexture" not in material:
            maps["mr_only"]=True
        if "occlusion" in maps:
            maps["occlusion_strength"]=material["occlusionTexture"].get("strength",1)
    return dict(output="asset.msf",maps=maps,material=surface,triangles=len(f),vertices=len(v),uv_present=uv is not None)


def pack_asset(args,out,plan):
    """Write one static UV0 mesh in index order, preserving original PNG bytes."""
    import numpy as np
    from meshshade_exchange import write_glb,finish_glb,CHANNELS
    import reconstruction
    src=Path(args["input"])
    material=args["material"]
    maps=material["maps"]
    if any(k not in CHANNELS and k!="height" for k,v in maps.items() if isinstance(v,str)):
        raise ValueError("Use scene export for additional texture channels")
    with src.open("rb") as file:
        magic,version,n,t=struct.unpack("<4sIII",file.read(16))
        if magic!=b"MSF1" or version not in (2,4) or 16+(20 if version==2 else 32)*n+12*t!=src.stat().st_size:
            raise ValueError("Expected a UV0 surface")
        if 160*n+320*t+sum(Path(v).stat().st_size*4 for v in maps.values() if isinstance(v,str))>plan["ram_budget_mb"]*rc.MIB:
            raise MemoryError("Insufficient memory budget for static export")
        v=np.fromfile(file,dtype="<f4",count=n*3).reshape(-1,3)[:,[0,2,1]].copy()
        v[:,2]*=-1
        f=np.fromfile(file,dtype="<u4",count=t*3).reshape(-1,3)
        uv=np.fromfile(file,dtype="<f4",count=n*2).reshape(-1,2)
        uv[:,1]=1-uv[:,1]
        authored=np.fromfile(file,dtype="<f4",count=n*3).reshape(-1,3)[:,[0,2,1]].copy() if version==4 else None
        if authored is not None:
            authored[:,2]*=-1
    d1,d2=(v[f[:,k]]-v[f[:,0]] for k in (1,2))
    def accumulate(vec):
        result=np.zeros_like(v,dtype=np.float64)
        for i in range(3):
            np.add.at(result,f[:,i],vec)
        return result
    def unit(a):
        length=np.linalg.norm(a,axis=1,keepdims=True)
        if not np.isfinite(length).all() or (length[used]<1.e-20).any():
            raise ValueError("Invalid normal or tangent frame")
        a[~used]=[0,0,1]
        a[used]/=length[used]
        return a
    used=np.zeros(n,dtype=bool)
    used[f]=True
    normal=unit(accumulate(np.cross(d1,d2)) if authored is None else authored.astype(np.float64))
    arrays={"POSITION":v,"NORMAL":normal,"TEXCOORD_0":uv}
    if "normal" in maps:
        a,b=(uv[f[:,k]]-uv[f[:,0]] for k in (1,2))
        det=a[:,0]*b[:,1]-a[:,1]*b[:,0]
        if np.any(abs(det)<1.e-14):
            raise ValueError("Repair collapsed UVs before tangent space export")
        u=accumulate((d1*b[:,1:]-d2*a[:,1:])/det[:,None])
        w=accumulate((d2*a[:,:1]-d1*b[:,:1])/det[:,None])
        tangent=unit(u-normal*(normal*u).sum(axis=1,keepdims=True))
        tangent[~used]=[1,0,0]
        arrays["TANGENT"]=np.column_stack((tangent,np.where((np.cross(normal,tangent)*w).sum(1)<0,-1.,1.)))
    if args.get("lightmap"):
        import xatlas
        pack=xatlas.PackOptions()
        pack.resolution=args["lightmap"]
        pack.padding=4
        chart=xatlas.ChartOptions()
        chart.max_iterations=1
        for cost in (2.,.8,.3,.1):
            chart.max_cost=cost
            atlas=xatlas.Atlas()
            atlas.add_mesh(np.ascontiguousarray(v),np.ascontiguousarray(f))
            atlas.generate(chart,pack)
            remap,indices,secondary=atlas[0]
            if (len(indices)==t and np.array_equal(remap[indices],f) and np.isfinite(secondary).all()
                    and np.min(secondary)>=0 and np.max(secondary)<=1 and not folded_fans(indices,secondary)):
                break
        else:
            raise ValueError("Invalid secondary lightmap UV atlas")
        arrays={key:value[remap] for key,value in arrays.items()}
        arrays["TEXCOORD_1"]=secondary
        f=indices
    data=bytearray()
    views,accessors=[],[]
    def append(a,index=False):
        entry=dict(bufferView=len(views),count=a.size if index else len(a),componentType=5125 if index else 5126,
                   type="SCALAR" if index else "VEC"+str(a.shape[1]))
        if not views:
            entry.update(min=a.min(axis=0).tolist(),max=a.max(axis=0).tolist())
        payload=a.astype("<u4" if index else "<f4",copy=False).tobytes()
        views.append(dict(buffer=0,byteOffset=len(data),byteLength=len(payload),target=34963 if index else 34962))
        accessors.append(entry)
        data.extend(payload)
        return len(views)-1
    prim=dict(attributes={k:append(a) for k,a in arrays.items()},indices=append(f,True),material=0)
    doc=dict(asset=dict(version="2.0",generator="MeshShade"),scene=0,scenes=[dict(nodes=[0])],nodes=[dict(mesh=0)],
             meshes=[dict(primitives=[prim])],materials=[dict(name="static")],buffers=[dict(byteLength=len(data))],
             accessors=accessors,bufferViews=views)
    if args.get("game_name"):
        doc["nodes"][0]["name"]=doc["meshes"][0]["name"]=args["game_name"]
    path=out/"static.glb"
    write_glb(path,doc,data)
    del data
    finish_glb(path,{"static":material})
    audit=reconstruction.validate_glb(path,profile=args["profile"],reference=args.get("reference"))
    if not audit["valid"]:
        raise ValueError("GLB validation failed: "+str(audit["errors"][0]))
    return dict(output=path.name,validation=audit,triangles=t,lightmap_uv="TEXCOORD_1" in arrays)


def folded_fans(indices,uv):
    """A UV fan spanning more than one revolution overlaps itself."""
    import numpy as np
    angles=np.zeros(len(uv))
    for start in range(0,len(indices),65536):
        triangles=indices[start:start+65536]
        points=uv[triangles].astype(np.float64)
        for i in range(3):
            a=points[:,(i+1)%3]-points[:,i]
            b=points[:,(i+2)%3]-points[:,i]
            area=np.abs(a[:,0]*b[:,1]-a[:,1]*b[:,0])
            if np.any(area<1.e-14):
                return True
            np.add.at(angles,triangles[:,i],np.arctan2(area,(a*b).sum(1)))
    return bool(np.any(angles>2*np.pi+1.e-5))


def retopology(args,out,plan):
    import numpy as np
    import fast_simplification
    import trimesh
    import xatlas
    path=Path(args["input"])
    if path.suffix==".msf":
        with path.open("rb") as file:
            magic,version,n,t=struct.unpack("<4sIII",file.read(16))
            if magic!=b"MSF1" or version not in (1,2,3,4) or 16+n*(12+8*(version in (2,4))+12*(version>2))+t*12!=path.stat().st_size:
                raise ValueError("Invalid MSF1 header")
            v=np.fromfile(file,dtype="<f4",count=n*3).reshape(-1,3)
            f=np.fromfile(file,dtype="<u4",count=t*3).reshape(-1,3)
            v=v[:,[0,2,1]].copy()
            v[:,2]*=-1  # Z-up -> glTF Y-up
    else:
        if path.suffix.lower()!=".glb":
            raise ValueError("Supply a self-contained GLB or MSF1")
        mesh=embedded_mesh(path,plan)
        v,f=mesh.vertices,mesh.faces
    if not len(f) or not np.isfinite(v).all() or f.min()<0 or f.max()>=len(v):
        raise ValueError("Invalid source mesh")
    before=len(f)
    print("Simplifying",before,"triangles",flush=True)
    if (before+len(v))*640 > plan["ram_budget_mb"]*rc.MIB:
        raise MemoryError("Retopology exceeds the available RAM budget")
    if args["faces"]<before:
        # A monotone stretch around the protected region raises the cost of
        # collapsing nearby edges in the quadric metric. Undo it before packing.
        focus=args.get("focus")
        if focus:
            low,high=(np.array(focus[k],dtype=np.float64) for k in ("min","max"))
            if np.any(high<=low):
                raise ValueError("Invalid focus bounds")
            centre=((high+low)*.5)[[0,2,1]]*[1,1,-1]
            radius=((high-low)*.5)[[0,2,1]]
            gain=focus.get("weight",2.)
            v=v+(gain-1)*np.clip(v-centre,-radius,radius)
        v,f=fast_simplification.simplify(np.asarray(v,dtype=np.float64),np.asarray(f,dtype=np.int32),
                                         target_count=args["faces"])
        if focus:
            v=v-(gain-1)*np.clip((v-centre)/gain,-radius,radius)
    if not len(f):
        raise ValueError("No triangles survived simplification")
    if len(f)>max(args["faces"]*1.5, args["faces"]+1000):
        raise ValueError(f"Simplifier reached {len(f)} faces for a target of {args['faces']}. Inspect components or reconstruct a clean volume before UV packing.")
    print("Unwrapping",len(f),"triangles",flush=True)
    pack=xatlas.PackOptions()
    pack.resolution=2048
    pack.padding=3
    pack.bruteForce=False
    chart=xatlas.ChartOptions()
    chart.max_iterations=1
    for attempt,cost in enumerate((2.,.8,.3,.1,.01),1):
        atlas=xatlas.Atlas()
        atlas.add_mesh(np.ascontiguousarray(v,dtype=np.float32),np.ascontiguousarray(f,dtype=np.uint32))
        chart.max_cost=cost
        atlas.generate(chart,pack)
        remap,indices,uv=atlas[0]
        if not folded_fans(indices,uv):
            break
        print("Folded UV fan, splitting charts",flush=True)
    else:
        raise ValueError("Folded or collapsed UV triangles. Repair the source or change the triangle target.")
    print("Writing GLB",flush=True)
    low=trimesh.Trimesh(v[remap],indices,process=False,visual=trimesh.visual.TextureVisuals(uv=uv))
    low.export(out/"low.glb")
    write_uv_surface(low,out/"low.msf")
    return dict(output="low.glb",surface="low.msf",source_faces=before,triangles=len(indices),unwrap_attempts=attempt,
                target_reached=len(indices)<=args["faces"],requires_reprojection=True,focus=args.get("focus"))


def write_uv_surface(mesh,path):
    import numpy as np
    with path.open("xb") as file:
        file.write(struct.pack("<4sIII",b"MSF1",2,len(mesh.vertices),len(mesh.faces)))
        xyz=np.asarray(mesh.vertices[:,[0,2,1]],dtype="<f4")
        xyz[:,1]*=-1
        xyz.tofile(file)
        np.asarray(mesh.faces,dtype="<u4").tofile(file)
        np.asarray(mesh.visual.uv,dtype="<f4").tofile(file)


def finish(args,out,plan):
    import numpy as np
    from PIL import Image,ImageOps
    from meshshade_exchange import read_gltf,write_glb
    from reconstruction import validate_glb
    mesh=embedded_mesh(args["input"],plan)
    paint=embedded_mesh(args["texture"],plan)
    if not np.array_equal(mesh.faces,paint.faces) or not np.allclose(mesh.visual.uv,paint.visual.uv,atol=1.e-6,rtol=0):
        raise ValueError("Texture geometry does not have the same indices and UV0")
    material=paint.visual.material
    base=material.baseColorTexture
    mr=material.metallicRoughnessTexture.convert("RGB")
    normal=picture(args["normal"]).convert("RGB")
    ao=picture(args["ao"]).convert("L")
    if normal.size!=ao.size or base.size!=mr.size:
        raise ValueError("Inconsistent bake or texture resolutions")
    if args.get("directx_normal",True):
        r,g,b=normal.split()
        normal=Image.merge("RGB",(r,ImageOps.invert(g),b))
    material.normalTexture=normal
    material.metallicRoughnessTexture=Image.merge("RGB",(ao.resize(mr.size),*mr.split()[1:]))
    material.metallicFactor=material.roughnessFactor=1.
    material.doubleSided=False
    mesh.visual.material=material
    # Compute tangent and handedness per UV copy in glTF coordinates.
    faces=mesh.faces
    uv=mesh.visual.uv.copy()
    uv[:,1]=1-uv[:,1]
    d1,d2=(mesh.vertices[faces[:,i]]-mesh.vertices[faces[:,0]] for i in (1,2))
    a,b=(uv[faces[:,i]]-uv[faces[:,0]] for i in (1,2))
    det=a[:,0]*b[:,1]-a[:,1]*b[:,0]
    if np.any(abs(det)<1.e-14):
        raise ValueError("Collapsed UV triangle. Repair UV0 and bake again.")
    def accumulate(delta):
        total=np.zeros_like(mesh.vertices)
        for i in range(3):
            np.add.at(total,faces[:,i],delta/det[:,None])
        return total
    t=accumulate(d1*b[:,1:]-d2*a[:,1:])
    b=accumulate(d2*a[:,:1]-d1*b[:,:1])
    # Match the area weighting used by calculate_normals on the MSF bake target.
    n=np.zeros_like(mesh.vertices)
    face_normals=np.cross(d1,d2)
    for i in range(3):
        np.add.at(n,faces[:,i],face_normals)
    norm=np.linalg.norm(n,axis=1,keepdims=True)
    if np.any(norm==0) or not np.isfinite(norm).all():
        raise ValueError("Degenerate target normal")
    n/=norm
    mesh.vertex_normals=n
    t-=n*(t*n).sum(1,keepdims=True)
    length=np.linalg.norm(t,axis=1,keepdims=True)
    if (length<1.e-10).any() or not np.isfinite(length).all():
        raise ValueError("Degenerate tangent basis")
    t/=length
    sign=np.where((np.cross(n,t)*b).sum(1)<0,-1.,1.)
    tangents=np.column_stack((t,sign)).astype("<f4").tobytes()
    path=out/"finished.glb"
    mesh.export(path,include_normals=True)
    doc,blob=read_gltf(path)
    prim=doc["meshes"][0]["primitives"][0]
    mat=doc["materials"][prim["material"]]
    mat["occlusionTexture"]=dict(mat["pbrMetallicRoughness"]["metallicRoughnessTexture"])
    prim["attributes"]["TANGENT"]=len(doc["accessors"])
    doc["accessors"].append(dict(bufferView=len(doc["bufferViews"]),componentType=5126,count=len(t),type="VEC4"))
    doc["bufferViews"].append(dict(buffer=0,byteOffset=len(blob),byteLength=len(tangents),target=34962))
    doc["buffers"][0]["byteLength"]=len(blob)+len(tangents)
    write_glb(path,doc,blob+tangents)
    audit=validate_glb(path)
    if not audit["valid"]:
        raise ValueError("Incomplete material: "+str(audit["errors"][0]))
    write_uv_surface(mesh,out/"finished.msf")
    base.save(out/"base_color.png")
    normal.save(out/"normal.png")
    material.metallicRoughnessTexture.save(out/"orm.png")
    return dict(output=path.name,surface="finished.msf",validation=audit,triangles=len(faces),dimensions_m=mesh.extents.tolist())


def bounded_convolution(torch,rows):
    """Keep global neighbour indices, materialize only one block of im2col."""
    from flex_gemm.ops.spconv.submanifold_conv3d import SubMConv3dFunction, Algorithm, spconv
    original=SubMConv3dFunction._sparse_submanifold_conv_forward
    def forward(feats,neighbor_cache,weight,bias=None):
        if spconv.ALGORITHM!=Algorithm.EXPLICIT_GEMM:
            return original(feats,neighbor_cache,weight,bias)
        neighbors=neighbor_cache["neighbor_map"].reshape(len(feats),-1) if len(feats) else []
        width=weight[0].numel()
        matrix=weight.flatten(1).T
        step=min(rows,max(1,(64*rc.MIB)//(width*feats.element_size())))
        output=None
        for start in range(0,len(feats),step):
            ids=neighbors[start:start+step].long()
            invalid=(ids==0xffffffff)|(ids<0)
            tile=feats[ids.masked_fill(invalid,0)]
            tile.masked_fill_(invalid.unsqueeze(-1),0)
            tile=tile.reshape(-1,width)
            product=tile@matrix if bias is None else torch.addmm(bias,tile,matrix)
            if output is None:
                output=product.new_empty((len(feats),matrix.shape[1]))
            output[start:start+len(product)].copy_(product)
            del tile,product,ids,invalid
        return output if output is not None else feats.new_empty((0,len(weight)))
    SubMConv3dFunction._sparse_submanifold_conv_forward=staticmethod(forward)


def trellis(op,args,out,plan):
    root=rc.folder("trellis")
    rc.kernel_cache(root)
    os.environ.update(LOCALMESH_ROOT=str(root),HF_HOME=str(root/"models/hf"),HF_HUB_OFFLINE="1",
                      TRANSFORMERS_OFFLINE="1",CUDA_VISIBLE_DEVICES=plan["gpu"]["uuid"])
    sys.path.insert(0,str(root/"localmesh-engine"))
    import numpy as np
    import torch
    from PIL import Image
    from localmesh_engine import Engine,config
    if not torch.cuda.is_available():
        raise RuntimeError("The selected GPU is inaccessible to this CUDA runtime")
    torch.cuda.set_device(0)
    torch.cuda.set_per_process_memory_fraction(min(1.,plan["gpu_budget_mb"]*rc.MIB/torch.cuda.get_device_properties(0).total_memory))
    bounded_convolution(torch,plan["tile_rows"])
    engine=Engine(low_vram=plan["low_vram"])
    pipe=engine.load()
    config.trellis("modules.sparse.conv.config").FLEX_GEMM_ALGO="explicit_gemm"
    source=picture(args.get("reference",args["input"]))
    if not source.getbbox():
        raise ValueError("Empty subject")
    source=source.crop(source.getbbox())
    source.thumbnail((1382,1382))
    # Match the conditioning image without an additional background-removal model.
    side=round(max(source.size)/.9)
    image=Image.new("RGB",(side,side),(0,0,0))
    image.paste(source,((side-source.width)//2,(side-source.height)//2),source)
    image.thumbnail((1536,1536))
    grid=args.get("resolution",512)
    with torch.inference_mode():
        if op=="ai.mesh.generate":
            from tqdm import tqdm
            pipe_type={512:"512",1024:"1024",1536:"1536_cascade"}[grid]
            with tqdm(desc="Shape stages",unit="stage") as progress:
                mesh=pipe.run(image,seed=args["seed"],pipeline_type=pipe_type,generate_texture_slat=False,
                              fill_holes=False,keep_only_shell=False,max_num_tokens=plan["token_cap"],
                              pbar=progress,use_tiled=True)[0]
            v=mesh.vertices.detach().float().cpu().numpy()
            f=mesh.faces.detach().int().cpu().numpy()
            np.savez(out/"partial.npz",v=v,f=f)
            os.replace(out/"partial.npz",out/"dual.npz")
            result=surface(v,f,args.get("size_m",1.),out)
            result.update(checkpoint="dual.npz",requested_grid=grid)
        else:
            from localmesh_engine import remaillage
            if Path(args["input"]).suffix.lower()!=".glb":
                raise ValueError("Supply the edited surface as a GLB")
            mesh=embedded_mesh(args["input"],plan)
            if getattr(mesh.visual,"uv",None) is None:
                raise ValueError("Unwrap UV0 first")
            glb,_,_=remaillage.texturer(pipe,mesh.copy(),image,seed=args["seed"],resolution=min(1024,grid),
                                         texture_size=args.get("atlas",1024),steps=16,guidance=5.)
            if not np.array_equal(mesh.faces,glb.faces) or not np.allclose(mesh.visual.uv,glb.visual.uv,atol=1.e-6,rtol=0):
                raise ValueError("Texture stage changed the UV layout")
            mesh.visual.material=glb.visual.material
            mesh.export(out/"textured.glb",include_normals=True)
            result=dict(output="textured.glb",requires_normal_bake=True)
        result["torch_peak_mb"]=torch.cuda.max_memory_allocated()//rc.MIB
        return result


if __name__=="__main__":
    request=json.loads(Path(sys.argv[1]).read_bytes())
    op,args,plan=request["op"],request["args"],request["plan"]
    out=Path(sys.argv[1]).parent
    if op=="asset.unpack":
        result=unpack_asset(args,out,plan)
    elif op=="asset.pack":
        result=pack_asset(args,out,plan)
    elif op=="ai.reference.segment":
        result=segment(args,out)
    elif op=="ai.mesh.resume":
        result=resume(args,out,plan)
    elif op=="ai.mesh.retopology":
        result=retopology(args,out,plan)
    elif op=="ai.mesh.finish":
        result=finish(args,out,plan)
    elif op in ("ai.mesh.generate","ai.mesh.texture"):
        result=trellis(op,args,out,plan)
    else:
        raise ValueError("Unknown inference stage")
    rc.write(out/"result.json",result)
