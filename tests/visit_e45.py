# SPDX-License-Identifier: GPL-3.0-or-later
"""One-step cuts at 1e-45 m, saved vents, full panels, walking and collisions."""
import argparse
from pathlib import Path
from visit_e36 import check_project


def check_precision(dest,exponent=45):
    """Compare reported centres against exact integer offsets after each save."""
    import json
    from decimal import Decimal, localcontext
    from itertools import combinations

    fields=("local_m","local_residual_m","local_tail_m","local_guard_m")
    if exponent>=54: fields+=("local_extra_m",)
    if exponent>=69: fields+=("local_remainder_m",)
    def centre(gap):
        return tuple(sum(Decimal.from_float(gap[field][i]) for field in fields) for i in range(3))

    def separation(a,b):
        return sum((x-y)**2 for x,y in zip(a,b)).sqrt()*10**exponent

    with localcontext() as ctx:
        ctx.prec=116 if exponent>=69 else 96
        errors=[]
        drifts=[]
        subdivisions=[]
        for test in (f"PanneauCompletE{exponent}",f"SeuilE{exponent}"):
            data=json.loads((dest/(test+".json")).read_text("utf8"))
            initial={}
            for stage in data["stages"]:
                by_offset={}
                for gap in stage["contours"]:
                    index,=gap["cuts"]
                    cut=stage["cuts"][index]
                    assert not cut["protected"]
                    offset=int(cut["offset_steps"])
                    assert offset not in by_offset
                    point=centre(gap)
                    origin=gap["origin_m"]
                    if offset in initial:
                        old_origin,old_point,old_segments=initial[offset]
                        assert origin==old_origin
                        drifts.append(separation(point,old_point))
                        if old_segments!=len(gap["outline_um"]):
                            subdivisions.append(dict(offset_steps=str(offset),segments_before=old_segments,
                                                     segments_after=len(gap["outline_um"]),drift_steps=str(drifts[-1])))
                    else:
                        initial[offset]=origin,point,len(gap["outline_um"])
                    by_offset[offset]=point
                for a,b in combinations(by_offset,2):
                    assert initial[a][0]==initial[b][0]
                    distance=separation(by_offset[a],by_offset[b])
                    errors.append(abs(distance-abs(a-b)))
        assert len(errors)==169 and len(drifts)==14
        assert max(errors)<Decimal("1e-12"),max(errors)
        assert max(drifts)<Decimal("1e-12"),max(drifts)
        if exponent>=57:
            assert {int(r["offset_steps"])>0 for r in subdivisions}=={False,True}
        result=dict(pairs=len(errors),rechecked_centres=len(drifts),decimal_precision=ctx.prec,
                    changed_subdivisions=subdivisions,
                    max_spacing_error_steps=str(max(errors)),max_drift_steps=str(max(drifts)))
    (dest/f"PrecisionE{exponent}.json").write_text(json.dumps(result,indent=2),"utf8")
    print("Verified",len(errors),"separations and",len(drifts),"preserved centres")


def check_upgrade(app,previous,dest):
    """Preserve signed offsets and protected openings on a copy of format 39."""
    import sys
    sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"examples"))
    from build_e45 import build
    check_conversion(app,previous,dest,build,45,39)


def check_conversion(app,previous,dest,build,exponent,old_format):
    import json
    import math
    from visit_levels import Client, visit_fixture
    from visit_microleaks import cut, ARM
    from visit_seal import inspect

    old_step=1/10**(exponent-3)
    limit=10**(exponent-9)
    shifts=[str(limit),str(limit-3),str(-limit),str(-limit+3),-3,0]
    rows=[dict(cut(0,.12,.58,old_step,.12,32,i%2==0),offset_steps=delta)
          for i,delta in enumerate(shifts)]
    with visit_fixture(app,previous,dest) as (sample,_,_,_,_,before), Client(app.parent/"bin/meshshade-cli.exe") as client:
        loaded=client.invoke("scene.open",path=str(sample))
        client.invoke("walk.wall",expected_revision=loaded["revision"],changes=[dict(id=ARM,lining_cuts=rows)])
        client.invoke("scene.save",path=str(sample))
        original=inspect(app,sample,sample.parent/"initial.json")
        upgraded=sample.parent/"upgraded"/sample.name
        build(sample,upgraded)
        client.invoke("scene.open",path=str(upgraded))
        state=client.invoke("walk.seal")
        expected=[dict(row,offset_steps=str(int(row["offset_steps"])*1000)) for row in rows]
        assert state["minimum_cut_m"]==1/10**exponent and state["cuts"]=={ARM:expected}
        converted=inspect(app,upgraded,sample.parent/"converted.json")
        assert original["protected_cuts"]==converted["protected_cuts"]==3
        assert original["air_links"]==converted["air_links"]==3
        errors=[]
        def ordered(report):
            return sorted(report["fine_gaps"],key=lambda g:g["cuts"])
        for left,right in zip(ordered(original),ordered(converted),strict=True):
            assert left["cuts"]==right["cuts"] and left["origin_m"]==right["origin_m"]
            assert abs(left["width_steps"]-1)<.001 and abs(right["width_steps"]-1000)<.001
            fields=("local_m","local_residual_m","local_tail_m","local_guard_m")
            if exponent>=54: fields+=("local_extra_m",)
            if exponent>=69: fields+=("local_remainder_m",)
            def component_error(i):
                return math.fsum(left.get(k,(0.,0.,0.))[i]-right[k][i] for k in fields)
            error=math.hypot(*(component_error(i) for i in range(3)))*10**exponent
            assert error<.01,error
            errors.append(error)
        assert len(errors)==3
        vents=expected[::2]
        client.invoke("walk.wall",expected_revision=state["revision"],changes=[dict(id=ARM,lining_cuts=vents)])
        client.invoke("scene.save",path=str(upgraded))
        client.invoke("scene.open",path=str(upgraded))
        assert client.invoke("walk.seal")["cuts"]=={ARM:vents}
        repaired=inspect(app,upgraded,sample.parent/"repaired.json")
        assert repaired["satisfactory"] and repaired["protected_cuts"]==3
        assert not repaired["obstructed"] and repaired["ports"]==9 and not repaired["exposed_after"]
    report=dict(files=before,unchanged=True,offsets_before=shifts,offsets_after=[r["offset_steps"] for r in expected],
                centre_errors_steps=errors,protected_after=vents,air_links_after=repaired["air_links"])
    (dest/f"MigrationE{exponent}.json").write_text(json.dumps(report,indent=2),"utf8")
    print(f"Format {old_format} to {old_format+1}: signed positions preserved and all three vents retained")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    cli.add_argument("--previous",type=Path,help="Also test upgrading a copy of the format 39 project")
    args=cli.parse_args()
    check_project(args.app.resolve(),args.project.resolve(),args.dest.resolve(),45)
    check_precision(args.dest.resolve())
    if args.previous:
        check_upgrade(args.app.resolve(),args.previous.resolve(),args.dest.resolve())
