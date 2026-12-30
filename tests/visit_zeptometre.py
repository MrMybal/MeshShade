# SPDX-License-Identifier: GPL-3.0-or-later
"""Zeptometre cuts, air probes, selective repairs, F8 and walking regressions."""
import argparse
from pathlib import Path
from visit_nanometre import check
from visit_femtometre import check_coincident
from visit_attometre import check_saved_square


def check_mixed_offsets(app,project,dest):
    """Keep vents from both prior formats and repair the slits beside them."""
    from visit_levels import Client, visit_fixture
    from visit_microleaks import ARM, cut
    from visit_seal import inspect

    # Both vents are 1 µm from the anchor. Place each slit centre 2 zm
    # inside the panel from the nearest vent edge, along a rotated axis.
    vents=[dict(cut(0,.12,.58,1e-18,.122,32,True),offset_am=10**12),
           dict(cut(0,.12,.58,1e-15,.122,32,True),offset_fm=-10**9)]
    slits=[dict(cut(0,.12,.58,1e-21,.12,32),offset_zm=d)
           for d in (10**15-502, -10**15+500002)]
    with visit_fixture(app,project,dest) as (sample,*_), Client(app.parent/"bin/meshshade-cli.exe") as client:
        client.invoke("scene.open",path=str(project))
        def verify(name,extra):
            rows=vents+extra
            revision=client.invoke("walk.seal")["revision"]
            client.invoke("walk.wall",expected_revision=revision,changes=[dict(id=ARM,lining_cuts=rows)])
            client.invoke("scene.save",path=str(sample))
            client.invoke("scene.open",path=str(sample))
            assert client.invoke("walk.seal")["cuts"]=={ARM:rows}
            report=inspect(app,sample,dest/(name+".json"))
            assert report["protected_cuts"]==2 and report["ports"]==9 and not report["obstructed"]
            assert report["air_links"]==len(extra) and report["satisfactory"]==(not extra)
            assert sorted(g["cuts"] for g in report["fine_gaps"])==[[i+2] for i in range(len(extra))]
            assert all(abs(g["width_zm"]-1)<.001 for g in report["fine_gaps"])
            return report
        pair=verify("UnitesMixtesZepto",slits)
        last=verify("ColmatageMixteZepto",slits[1:])
        kept=next(g for g in pair["fine_gaps"] if g["cuts"]==[3])
        remaining,=last["fine_gaps"]
        assert kept["point"]==remaining["point"]
        assert verify("EventsMixtesZepto",[])["exposed_after"]==0
    print("Both legacy vents retained beside 1 zm slits at opposite offsets")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    paths=args.app.resolve(),args.project.resolve(),args.dest.resolve()
    check(*paths,zepto=True)
    check_coincident(*paths,zepto=True)
    check_saved_square(*paths,zepto=True)
    check_mixed_offsets(*paths)
