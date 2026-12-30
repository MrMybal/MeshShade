# SPDX-License-Identifier: GPL-3.0-or-later
"""Attometre cuts, air probes, selective repairs, F8 and walking regressions."""
import argparse
import json
from pathlib import Path
from visit_nanometre import check, square_input
from visit_femtometre import check_coincident


def check_saved_square(app,project,dest,zepto=False,yocto=False,ronto=False,quecto=False,subquecto=False,step_exponent=0):
    """The test square must survive Ctrl+S, reopening and a second save after repair."""
    from visit_levels import Client, visit_fixture, click
    from visit_microleaks import probe, panel, ARM
    from visit_seal import inspect, status

    def save(frame):
        return [dict(frame=frame,ctrl=True,key="save"),
                dict(frame=frame+2,ctrl=False,key="save",down=False)]

    if step_exponent: suffix,unit,tag=f"E{step_exponent}",10**step_exponent,"steps"
    elif subquecto: suffix,unit,tag="Subquecto",10**33,"subqm"
    elif quecto: suffix,unit,tag="Quecto",10**30,"qm"
    elif ronto: suffix,unit,tag="Ronto",10**27,"rm"
    elif yocto: suffix,unit,tag="Yocto",10**24,"ym"
    elif zepto: suffix,unit,tag="Zepto",1e21,"zm"
    else: suffix,unit,tag="Atto",1e18,"am"
    version=json.loads(project.read_text("utf8"))["version"]
    minimum=json.loads((dest/("Controle"+suffix+".json")).read_text("utf8"))["minimum_cut_m"]
    with visit_fixture(app,project,dest) as (sample,replay,_,records,_,before):
        events=square_input(unit,minimum)+click(87,1120,542)+save(96)
        typed,shown=replay("CarreSauve"+suffix,events,155,sample)
        data=json.loads(sample.read_text("utf8"))
        row,=data["walk_layout"]["building"]["envelope"]["edits"][ARM]["lining_cuts"]
        assert data["version"]==version and row["width"]==row["height"]==1/unit
        opened,=replay("CarreRouvert"+suffix,probe(6),use=sample)
        assert status(opened)==status(shown)==status(typed)
        assert len(status(opened)["fine_gaps"])==1
        repair=panel()+probe(43)+click(45,1110,311)+probe(52)+save(56)
        start,done=replay("CarreRepare"+suffix,repair,115,sample)
        assert status(opened)==status(start) and not status(done)["fine_gaps"]
        with Client(app.parent/"bin/meshshade-cli.exe") as client:
            client.invoke("scene.open",path=str(sample))
            assert not client.invoke("walk.seal")["cuts"]
        actual=inspect(app,sample,dest/("CarreFinal"+suffix+".json"))
        assert actual==json.loads((dest/("Controle"+suffix+".json")).read_text("utf8"))
    report=dict(records=records,files=before,unchanged=True,cut=row,
                checks=sum(len(rows) for rows in records.values()))
    (dest/("Sauvegarde"+suffix+".json")).write_text(json.dumps(report,ensure_ascii=False,indent=2),"utf8")
    print(f"Reopened 1 {tag} square, repaired and verified the saved project")


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("app",type=Path)
    cli.add_argument("project",type=Path)
    cli.add_argument("dest",type=Path)
    args=cli.parse_args()
    check(args.app.resolve(),args.project.resolve(),args.dest.resolve(),atto=True)
    check_coincident(args.app.resolve(),args.project.resolve(),args.dest.resolve(),atto=True)
    check_saved_square(args.app.resolve(),args.project.resolve(),args.dest.resolve())
