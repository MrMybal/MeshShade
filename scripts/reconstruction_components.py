# SPDX-License-Identifier: GPL-3.0-or-later
"""Private optional runtimes. No imports from a model distribution during discovery."""
import contextlib
import csv
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request
import zipfile

WIN = os.name == "nt"
HOME = Path(os.environ.get("MESHSHADE_AI_HOME") or
            Path(os.environ.get("LOCALAPPDATA" if WIN else "XDG_DATA_HOME") or Path.home()/".local/share")/"MeshShade/ai").resolve()
EXE = ".exe" if WIN else ""
MIB = 1024**2
ENGINE = "c30fb47f8a57f1c68650697a7b99bc2c2399be23"
WEIGHTS = "72e67cbb4e8442b9257ed5a239f4662c776c3a5d"
DINO = "ea8dc2863c51be0a264bab82070e3e8836b02d51"
QWEN = "f982a07559d4a2f6c8744d840bf6fccab30eea96"
PACKAGES = {
    "geometry": ("numpy==2.2.6", "pillow==11.3.0", "trimesh==4.7.4", "fast-simplification==0.1.12", "xatlas==0.0.11"),
    "segmentation": ("numpy==2.2.6", "pillow==11.3.0", "onnxruntime==1.22.1"),
    "trellis": ("transformers>=5,<6", "huggingface_hub>=1", "safetensors", "einops", "numpy>=2", "trimesh",
                "pillow>=11", "opencv-python-headless", "scipy", "scikit-image", "zstandard", "kornia", "timm",
                "easydict", "tqdm", "nvidia-ml-py", "xatlas", "packaging", "psutil", "ninja", "setuptools==79.0.1",
                "wheel", "git+https://github.com/EasternJournalist/utils3d.git@9a4eb15e4021b67b12c460c7057d642626897ec8"),
}
# Disk reservations, not predictions of CUDA allocations.
DISK = {"geometry": 500, "segmentation": 600, "qwen": 6500, "trellis": 30000}
VERSION = {"geometry": "1", "segmentation": "u2netp-1", "qwen": QWEN+"-b8500", "trellis": "t2-"+ENGINE[:10]+"-"+WEIGHTS[:10]+"-1"}
MODEL = "Qwen3VL-8B-Instruct-Q4_K_M.gguf"
VISION = "mmproj-Qwen3VL-8B-Instruct-Q8_0.gguf"
WHEELS = {
    "cumesh-1.0": "125077f7cdbb3f274ed599abc17634af1aa2bdaac4f0354f91671acdf28c91b3",
    "flex_gemm-0.0.1": "410efe0dddc64ce7379fdb157f1336b338e7bf9821c097de3d9b32839158869b",
    "natten-0.21.6": "9a494a9e1642775e08e187934938c661d1279ab43e6ed29af7a5bbde25d875fb",
    "o_voxel-0.0.1": "4126de7c3578d966a0d079d7a0eefcfbaf80dc1f28482649ba390cfed121bda3",
}


def sha(path):
    with path.open("rb") as f:
        digest=hashlib.sha256()
        for block in iter(lambda:f.read(MIB),b""):
            digest.update(block)
        return digest.hexdigest()


def write(path, data):
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as out:
        out.write(json.dumps(data, ensure_ascii=False, allow_nan=False, indent=2).encode())
    # A Windows reader can briefly hold status.json without FILE_SHARE_DELETE.
    try:
        for attempt in range(9):
            try:
                os.replace(out.name,path)
                return
            except PermissionError:
                if not WIN or attempt==8:
                    raise
                time.sleep(.025*(attempt+1))
    finally:
        Path(out.name).unlink(missing_ok=True)


@contextlib.contextmanager
def lock(path,wait_s=0):
    path.parent.mkdir(parents=True, exist_ok=True)
    deadline=time.monotonic()+wait_s
    with path.open("a+b") as f:
        while True:
            f.seek(0)
            try:
                if WIN:
                    import msvcrt
                    msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
                else:
                    import fcntl
                    fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except OSError as e:
                if time.monotonic()>=deadline:
                    raise RuntimeError("Busy: " + path.name + ". Wait for the active job.") from e
                time.sleep(.25)
        yield


def host_memory():
    if WIN:
        import ctypes
        values = (ctypes.c_uint64*8)()
        values[0] = ctypes.sizeof(values)
        if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(values)):
            raise OSError("Cannot query RAM")
        return values[1]//MIB, values[2]//MIB
    mem = {k:int(v.split()[0])//1024 for k,v in
           (line.split(":") for line in Path("/proc/meminfo").read_text().splitlines())}
    total, avail = mem["MemTotal"], mem["MemAvailable"]
    root = Path("/sys/fs/cgroup")
    for line in Path("/proc/self/cgroup").read_text().splitlines():
        if line.startswith("0::"):
            group = (root/line[3:].lstrip("/")).resolve()
            while group.is_relative_to(root):
                try:
                    cap = int((group/"memory.max").read_text())
                    used = int((group/"memory.current").read_text())
                    total, avail = min(total, cap//MIB), min(avail, max(0, cap-used)//MIB)
                except (OSError, ValueError):
                    pass
                group = group.parent
    return total, avail


def hardware():
    total, avail = host_memory()
    devices = []
    error = ""
    try:
        lines = subprocess.check_output(["nvidia-smi", "--query-gpu=index,uuid,name,memory.total,memory.free,compute_cap,driver_version",
                                         "--format=csv,noheader,nounits"], text=True, timeout=8, stderr=subprocess.STDOUT)
        for i, uuid, name, size, free, arch, driver in csv.reader(lines.splitlines(), skipinitialspace=True):
            devices.append(dict(index=int(i), uuid=uuid, name=name, total_mb=int(size), free_mb=int(free),
                                compute=arch, driver=driver))
    except (OSError, subprocess.SubprocessError, ValueError) as e:
        error = str(e)
    target = next(p for p in (HOME,*HOME.parents) if p.exists())
    return dict(system=platform.system(), arch=platform.machine(), ram_mb=total, available_mb=avail,
                disk_mb=shutil.disk_usage(target).free//MIB, gpus=devices, probe_error=error, store=str(HOME))


def budget(hw, component, args):
    gpu = next((g for g in hw["gpus"] if g["index"]==args.get("gpu",0)), None)
    if gpu and not (gpu["uuid"].startswith("GPU-") and all(c.isalnum() or c=="-" for c in gpu["uuid"])):
        raise ValueError("Invalid GPU identity")
    reserve = max(1024, args.get("reserve_mb",2048), (gpu["total_mb"]//10 if gpu else 0))
    free = max(0,gpu["free_mb"]-reserve) if gpu else 0
    reserve_ram=max(512,min(4096,hw["ram_mb"]//8),args.get("reserve_ram_mb",0))
    ram = hw["available_mb"] - reserve_ram
    need = {"geometry":512, "segmentation":1024, "trellis":8192, "qwen":7680}.get(component,256)
    if ram < need:
        raise MemoryError(f"Only {ram} MiB RAM after reserve. Need {need} MiB for {component}.")
    if component=="trellis":
        grid = args.get("resolution",512)
        needed = max({512:7500,1024:11500,1536:20500}[grid], 12000 if args.get("atlas",0)>=4096 else 0)
        if free < needed:
            raise MemoryError(f"CUDA budget {free} MiB after reserve. Need {needed} MiB. Reduce resolution or use a remote GPU.")
    # Allow for vision encoder and Vulkan scratch space in addition to the Q4 weights.
    use_gpu=component=="trellis" or (component=="qwen" and free>=12288 and len(hw["gpus"])==1)
    return dict(ram_budget_mb=ram, gpu_budget_mb=free, gpu=gpu, use_gpu=use_gpu,
                reserve_mb=reserve,reserve_ram_mb=reserve_ram,
                low_vram=free<22000, token_cap=min(65536, int(free*2.35)), tile_rows=16384 if free<16000 else 65536)


def folder(name):
    return HOME/name/VERSION[name]


def python(root):
    return root/("env/Scripts/python.exe" if WIN else "env/bin/python")


def inspect(name, verify=False):
    root = folder(name)
    result = dict(component=name, version=VERSION[name], budget_disk_mb=DISK[name], path=str(root), state="absent")
    receipt = root/"installed.json"
    if receipt.is_file():
        doc = json.loads(receipt.read_bytes())
        errors = []
        for rel, item in doc["files"].items():
            f = root/rel
            if (not f.is_relative_to(root) or ".." in Path(rel).parts or not f.is_file() or
                    f.stat().st_size != item["size"] or (verify and sha(f)!=item["sha256"])):
                errors.append(rel)
        ready = bool(doc["files"]) and not errors and doc.get("version")==VERSION[name]
        result.update(state=("verified" if verify else "installed") if ready else "damaged",
                      errors=errors[:12], size=sum(f["size"] for f in doc["files"].values()))
    elif root.exists():
        result.update(state="incomplete")
    return result


def fetch(url, dest, digest):
    if dest.exists() and sha(dest)==digest:
        return dest
    tmp = dest.with_suffix(dest.suffix+".part")
    with urllib.request.urlopen(url,timeout=120) as source, tmp.open("wb") as out:
        shutil.copyfileobj(source,out,1024*1024)
    if sha(tmp)!=digest:
        raise ValueError("SHA-256 mismatch: "+dest.name)
    os.replace(tmp,dest)
    return dest


def install_qwen(root):
    base = "https://github.com/ggml-org/llama.cpp/releases/download/b8500/llama-b8500-bin-"
    if WIN:
        file = fetch(base+"win-vulkan-x64.zip",root/"llama.zip","7504827944922c8cb417e7413e8b9dc83780956e002b995632148e2467645229")
        with zipfile.ZipFile(file) as archive:
            archive.extractall(root/"bin")
    else:
        file = fetch(base+"ubuntu-vulkan-x64.tar.gz",root/"llama.tar.gz","e290f0a24a1fa91f50fb248bbcc23d0279e48a633b5aacfaf7d9de333a6a173a")
        with tarfile.open(file) as archive:
            archive.extractall(root/"bin",filter="data")
    if not list((root/"bin").rglob("llama-mtmd-cli"+EXE)):
        raise RuntimeError("llama-mtmd-cli missing in runtime")
    url="https://huggingface.co/Qwen/Qwen3-VL-8B-Instruct-GGUF/resolve/"+QWEN+"/"
    fetch(url+MODEL,root/MODEL,"67d1659bfe71b89d50b45a4ad1a9e5b997e5bb16ce5da66a6a6167abd569e9e2")
    fetch(url+VISION,root/VISION,"c6ba85508d82f42590e6eb77d5340369ab6fecf107a7561d809523d8aa5f3bfd")


def kernel_cache(root):
    cache=root/"cache"
    cache.mkdir(exist_ok=True)
    os.environ.update(FLEX_GEMM_AUTOTUNE_CACHE_PATH=str(cache/"flex.json"),
                      TRITON_CACHE_DIR=str(cache/"triton"), TORCHINDUCTOR_CACHE_DIR=str(cache/"inductor"))


def install_trellis(root, run, pip):
    kernel_cache(root)
    if not shutil.which("git") or not hardware()["gpus"]:
        raise RuntimeError("TRELLIS requires Git and an NVIDIA GPU accessible to nvidia-smi")
    if not WIN and not shutil.which("nvcc"):
        raise RuntimeError("Install the CUDA 12.8 toolkit and add nvcc to PATH for native Linux extensions")
    repo="facebook/dinov3-vitl16-pretrain-lvd1689m"
    pip("huggingface_hub>=1")
    run(python(root),"-I","-c","from huggingface_hub import get_hf_file_metadata,hf_hub_url; import sys; "
        "get_hf_file_metadata(hf_hub_url(sys.argv[1],'model.safetensors',revision=sys.argv[2]))",repo,DINO)
    def checkout(repo,rev):
        dest=root/repo.split("/")[-1]
        if not (dest/".git").exists():
            run("git","clone","--no-checkout","https://github.com/"+repo+".git",dest)
        run("git","-C",dest,"checkout","--detach",rev)
        run("git","-C",dest,"submodule","update","--init","--recursive")
        return dest
    pip("torch==2.8.0+cu128","torchvision==0.23.0+cu128","--index-url","https://download.pytorch.org/whl/cu128")
    pip(*PACKAGES["trellis"])
    engine=checkout("Quentincls/localmesh-engine",ENGINE)
    if WIN:
        pip("triton-windows>=3.4,<3.5")
        for key,digest in WHEELS.items():
            filename=key+"-cp312-cp312-win_amd64.whl"
            pip(str(fetch("https://github.com/Quentincls/localmesh-engine/releases/download/wheels-cp312-cu128/"+filename,
                          root/filename,digest)),"--no-deps")
    else:
        os.environ.update(MAX_JOBS="2",CMAKE_BUILD_PARALLEL_LEVEL="2")
        includes=list((root/"env/lib/python3.12/site-packages/nvidia").glob("*/include"))
        os.environ["CPATH"]=os.pathsep.join(map(str,includes))+os.pathsep+os.environ.get("CPATH","")
        for source in [checkout("JeffreyXiang/FlexGEMM","6dd94a859c26ee8246888502eada3dd8ad85532e"),
                       checkout("microsoft/TRELLIS.2","75fbf0183001ed9876c8dbb35de6b68552ee08bd")/"o-voxel",
                       checkout("JeffreyXiang/CuMesh","12289e1062f0603f2f0d0771b02e1395d247f26f")]:
            pip(str(source),"--no-build-isolation","--no-deps")
    # Compatibility fixes only in this private, pinned checkout.
    package=engine/"localmesh_engine"
    for path,before,after in [
        (package/"patches.py", "self.model.rope_embeddings(image)",
         "(getattr(self.model,'rope_embeddings',None) or self.model.rotary_emb)(image)"),
        (package/"owned_tiled_mesh.py","from o_voxel.convert import tiled_flexible_dual_grid_to_mesh as _legacy_tiled_mesh",
         "import o_voxel.convert as _conversion\n_legacy_tiled_mesh=getattr(_conversion,'tiled_flexible_dual_grid_to_mesh',None)")]:
        source=path.read_text(encoding="utf-8").replace(before,after)
        compile(source,str(path),"exec")
        path.write_text(source,encoding="utf-8")
    trellis=package/"_vendu_trellis2/trellis2"
    for path in [*list((trellis/"models").rglob("*.py")),trellis/"modules/utils.py"]:
        source=path.read_text(encoding="utf-8")
        if "torch.bfloat16" in source and "is_bf16_supported" not in source:
            source=source.replace("torch.bfloat16","(torch.bfloat16 if torch.cuda.is_bf16_supported() else torch.float16)")
            compile(source,str(path),"exec")
            path.write_text(source,encoding="utf-8")
    os.environ["LOCALMESH_ROOT"]=str(root)
    run(python(root),"-I","-c","import sys; sys.path.insert(0,sys.argv[1]); "
        "from localmesh_engine import config; config.bootstrap(); "
        "import torch,cumesh,flex_gemm,o_voxel; assert torch.cuda.is_available()",engine)
    download = ("from huggingface_hub import snapshot_download as get; import sys; "
                "get(sys.argv[1],revision=sys.argv[2],local_dir=sys.argv[3],allow_patterns=sys.argv[4:],max_workers=2)")
    models=root/"models"
    run(python(root),"-I","-c",download,repo,DINO,models/repo,"*.json","*.safetensors")
    run(python(root),"-I","-c",download,"Qtn-Cls/LocalMeshEngine",WEIGHTS,models,
        "TRELLIS.2-4B/*","microsoft/*")
    if not (models/"TRELLIS.2-4B/pipeline_fp8.json").is_file() or not (models/repo/"model.safetensors").is_file():
        raise ValueError("Incomplete TRELLIS.2 or DINOv3 model")


def uv_binary():
    binary=shutil.which("uv")
    if binary:
        return Path(binary)
    if platform.machine().lower() not in ("amd64","x86_64"):
        raise RuntimeError("Install uv for this CPU architecture")
    if WIN:
        leaf="38/82/94f08992eeb193dc3d5baac437d1867cd37f040f34c7b1a4b1bde2bc4b4b/uv-0.8.22-py3-none-win_amd64.whl"
        digest="cda349c9ea53644d8d9ceae30db71616b733eb5330375ab4259765aef494b74e"
    else:
        leaf="3a/a9/a83cee9b8cf63e57ce64ba27c77777cc66410e144fd178368f55af1fa18d/uv-0.8.22-py3-none-manylinux_2_17_x86_64.manylinux2014_x86_64.whl"
        digest="8efec4ef5acddc35f0867998c44e0b15fc4dace1e4c26d01443871a2fbb04bf6"
    with lock(HOME/"bootstrap.lock"):
        wheel=fetch("https://files.pythonhosted.org/packages/"+leaf,HOME/"uv.whl",digest)
        target=HOME/("uv-0.8.22"+EXE)
        with zipfile.ZipFile(wheel) as z:
            path=next(p for p in z.namelist() if p.endswith("/scripts/uv"+EXE))
            if not target.is_file() or sha(target)!=hashlib.sha256(z.read(path)).hexdigest():
                target.write_bytes(z.read(path))
                target.chmod(0o700)
        return target


def install(name, confirm):
    if confirm is not True:
        raise PermissionError("Confirm the package size and upstream terms before installing")
    root=folder(name)
    if hardware()["disk_mb"]<DISK[name]:
        raise OSError("Insufficient space for "+name)
    with lock(HOME/(name+".lock")):
        if inspect(name,True)["state"]=="verified":
            return inspect(name)
        root.mkdir(parents=True,exist_ok=True)
        log=root/"install.log"
        def run(*cmd):
            with log.open("ab") as out:
                if subprocess.run(cmd,stdout=out,stderr=subprocess.STDOUT,stdin=subprocess.DEVNULL).returncode:
                    raise RuntimeError(f"Install failed. See {log}. DINOv3 requires authorized Hugging Face access." if name=="trellis"
                                       else f"Install failed. See {log}")
        if name=="qwen":
            install_qwen(root)
        else:
            uv=uv_binary()
            os.environ.setdefault("UV_CACHE_DIR",str(HOME/"uv-cache"))
            os.environ["UV_PYTHON_INSTALL_DIR"]=str(HOME/"python")
            if not python(root).is_file():
                run(uv,"venv","--python","3.12",root/"env")
            def pip(*args):
                run(uv,"pip","install","--python",python(root),*args)
            if name=="trellis":
                install_trellis(root,run,pip)
            else:
                pip(*PACKAGES[name])
                if name=="segmentation":
                    fetch("https://github.com/danielgatis/rembg/releases/download/v0.0.0/u2netp.onnx",root/"u2netp.onnx",
                          "309c8469258dda742793dce0ebea8e6dd393174f89934733ecc8b14c76f4ddd8")
        files={}
        for f in root.rglob("*"):
            rel=f.relative_to(root)
            if not f.is_file() or f in (log,root/"installed.json") or set(rel.parts)&{".git","__pycache__",".cache","cache"}:
                continue
            files[rel.as_posix()]={"size":f.stat().st_size,"sha256":sha(f)}
        write(root/"installed.json",dict(version=VERSION[name],files=files))
        return inspect(name)
