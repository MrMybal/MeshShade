# SPDX-License-Identifier: GPL-3.0-or-later
"""Reproduce the published comparison and a separate, paired CLI experiment."""
import argparse
from contextlib import ExitStack
import csv
from html import escape
from pathlib import Path
import time

from incremental import verify
from qualification import Client, ROOT, check, read, sha, sources, summarize, working_set, write
from qualification_report import STYLE, METRICS, LABELS, num, table

PAIR = {
    "first": "Première validation",
    "again": "Sans modification",
    "preview": "Aperçu de la porte à 6 m",
    "apply": "Modification locale",
    "after": "Validation après modification",
    "ring": "Ajout sur l’anneau",
    "move": "Déplacement vers le vol",
    "remove": "Retrait de l’obstacle",
    "rss": "Mémoire après validation",
}


def run(c, source):
    times, reports = {}, {}
    def capture(label, op="plan.validate", **args):
        start = time.perf_counter_ns()
        value = c.invoke(op,**args)
        times[label] = (time.perf_counter_ns()-start)/1e6
        reports[label] = value
        return value

    c.invoke("scene.new",reset_history=True)
    c.invoke("scene.open",path=str(source))
    r = capture("first")
    check(r["clear"], "Initial conflict")
    times["rss"] = working_set(c.process.pid)
    capture("again")
    args = dict(changes=[dict(id="escale.porteT",width=6)],expected_revision=r["revision"])
    preview = capture("preview","plan.preview",request_id=1,**args)
    check(not preview["clear"], "Missing preview conflict")
    # Compare payloads for all edited components. The old CLI may additionally
    # report geometrically unchanged objects when interning loaded meshes.
    changed = preview.pop("changed_geometry")
    reports["components"] = {o["name"]:o for o in changed if o["name"].startswith("escale.murT")}
    check(len(reports["components"])==3, "Incomplete door preview")
    check(not capture("apply","plan.apply",**args)["clear"],"Missing conflict on apply")
    capture("after")
    oid = c.invoke("mesh.add",type="box",name="Temoin",position=[0,95,-38],dimensions=[.1]*3)["id"]
    check(not capture("ring")["walking"]["ring"],"Missed ring obstacle")
    c.invoke("object.transform",id=oid,position=[-205,34,-4.6])
    moved = capture("move")
    check(moved["walking"]["ring"] and sum(not f["clear"] for f in moved["flights"])==4, "Move")
    c.invoke("object.remove",id=oid)
    check(all(f["clear"] for f in capture("remove")["flights"]), "Removal")
    return times,reports,len(changed)


def paired(first,second,source,count):
    values = [{k:[] for k in PAIR} for _ in range(2)]
    with ExitStack() as stack:
        clients = [stack.enter_context(Client(str(cli))) for cli in (first,second)]
        for i in range(-2,count):
            result = [None,None]
            for j in (i%2,1-i%2):
                result[j]=run(clients[j],source)
            check(result[0][1]==result[1][1],"CLI diagnostics differ")
            if i>=0:
                for j in (0,1):
                    for key,v in result[j][0].items():
                        values[j][key].append(v)
            if (i+1)%10==0 and i>=0:
                print(i+1,"matched pairs",flush=True)
    return dict(n=count, warmup=2, all_equal=True, preview_counts=[item[2] for item in result],
                versions=[{k:summarize(samples) for k,samples in v.items()} for v in values])


def compare(original,current):
    for k in ("gpu","cpu","threads","system","resolution","runs","warmup","python","cases","exports"):
        check(original[k]==current[k], "Protocol mismatch "+k)
    check(original["complete"] and current["complete"],"Incomplete campaign")
    for name in original["timings"]:
        for k,r in original["timings"][name].items():
            check(r["n"]==current["timings"][name][k]["n"], "Sample size "+name)


def summary_rows(groups,writer):
    rows = []
    for group,label,unit,a,b in groups:
        delta = (b["median"]/a["median"]-1)*100
        d95 = (b["p95"]/a["p95"]-1)*100
        def colored(d):
            style = "ok" if d<0 else "neg"
            return f'<span class="{style}">{d:+.1f} %</span>'.replace(".",",")
        rows.append([escape(label)+" · "+unit,num(a["median"]),num(b["median"]),colored(delta),
                     num(a["p95"]),num(b["p95"]),colored(d95)])
        writer.writerow([group,label,unit,a["n"],*[str(x).replace(".",",") for x in
                         (a["median"],b["median"],round(delta,3),a["p95"],b["p95"],round(d95,3))]])
    return table(["Opération","Lot 7","Lot 8","Écart médian","P95 lot 7","P95 lot 8","Écart P95"],rows)


def graphs(series):
    panels = []
    for key in ("validation_ms","preview_ms","door_ms"):
        a,b = [s[key]["median"] for s in series]
        peak = max(a,b)
        bar = lambda x,ink: f'<div class="track"><span style="display:block;width:{100*x/peak:.3f}%;height:100%;background:{ink}"></span></div>'
        panels.append(f"""<div><h3>{METRICS[key]}</h3>
        <p>Lot 7 <b>{num(a)} ms</b></p>{bar(a,"#788997")}
        <p>Lot 8 <b>{num(b)} ms</b></p>{bar(b,"#0b847b")}</div>""")
    return '<div class="stats">'+"".join(panels)+"</div>"


def render(old,new,path):
    data = read(path/"controle.json")
    pairs, cases = data["paired"],data["cases"]
    station = [base["timings"]["Confluence"] for base in (old,new)]
    with (path/"comparaison.csv").open("w",encoding="utf-8-sig",newline="") as stream:
        writer=csv.writer(stream,delimiter=";")
        writer.writerow(["groupe","mesure","unite","n_par_lot","mediane7","mediane8","variation_pct","p95_7","p95_8","variation_p95_pct"])
        primary = summary_rows([("Confluence",label,"Mio" if key=="rss_mib" else "ms",station[0][key],station[1][key])
                                for key,label in METRICS.items()],writer)
        direct = summary_rows([("alternance",label,"Mio" if key=="rss" else "ms",pairs["versions"][0][key],pairs["versions"][1][key])
                               for key,label in PAIR.items()],writer)
        others = summary_rows([("validation",LABELS[name],"ms",old["timings"][name]["validation_ms"],
                              new["timings"][name]["validation_ms"]) for name in new["timings"]],writer)
    rows=[]
    for r in cases:
        detail = r["routes"]+r["flights"]+r["walking"]
        paths = "<br>".join(map(escape,detail)) if len(detail)<=7 else "Tous les trajets"
        cells=[escape(r["case"]),str(len(r["changed"])),str(r["computed"]),str(r["reused"]),
               escape("Libre" if r["clear"] else "Conflit prévu"),paths or "—"]
        rows.append(cells)
    changes=table(["Scénario","Objets touchés","Recalculés","Réutilisés","État","Trajets recalculés"],rows,"left")
    style = STYLE+""".stats .track{height:9px;background:#eef2f4;border-radius:4px;padding:0;overflow:hidden}
.stats b{float:right;color:#162f3c}.stats h3{margin-bottom:16px}.stats>div{display:block}
.stats{border:1px solid #d6e0e1;border-radius:8px;margin:18px 0}
.note{padding:16px 21px;border-left:4px solid #13877a;background:#e4f3ef;color:#163836}
.left td:first-child{max-width:320px;white-space:normal} .left td:last-child{font-family:Consolas,monospace;font-size:13px}
@media(max-width:850px){.stats{grid-template-columns:1fr}}"""
    doc=f"""<!doctype html><html lang="fr"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Lot 8 · Validation de Confluence</title>
<style>{style}</style></head><body>
<header><div><b>MESHSHADE &nbsp; / &nbsp; LOT 08</b><h1>Validation de Confluence</h1>
<p>313 objets · 6 livraisons · 6 vols · 52 tronçons piétons · {escape(new['gpu'])}</p>
<nav><a href="#mesures">Mesures des lots</a><a href="#direct">Essais alternés</a><a href="#cas">Contrôles par cas</a>
<a href="comparaison.csv">Synthèse CSV</a><a href="../Bilan/Recette.html">Recette complète</a></nav></div></header>
<main><h2 id="mesures">Lot 7 et lot 8 sur la même station</h2>
<p>Durées médianes en millisecondes. Chaque paire de barres utilise sa propre échelle.</p>
{graphs(station)}
<p class="note">Rétrécir une porte d’Escale recalcule trois objets et une livraison. Les 63 autres contrôles sont conservés.
La plateforme commune, elle, concerne les six livraisons.</p>
<p>Deux séries par lot, avec les mêmes 21 projets et le même script. Les premiers contrôles sont mesurés après réouverture,
avant réutilisation des résultats. L’aperçu SDK suit ce premier contrôle. Une variation négative indique une diminution.
Le P95 est la valeur au rang supérieur de 95 % des observations.</p>
{primary}
<p>Les durées de validation, d’aperçu et d’enregistrement comprennent le dialogue avec la CLI. Les images et les gestes sont
mesurés dans l’éditeur Vulkan à 1 440 × 880, jusqu’au retour de la présentation. La mémoire est relevée après ouverture du document.</p>
<h2 id="direct">Essais alternés des deux exécutables</h2>
<p>Un même poste peut être plus ou moins chargé selon la campagne.
Les exécutables des lots 7 et 8 ont donc aussi été rejoués dans la même session en alternant l’ordre de passage.
Deux tours de chauffe sont écartés. Le tableau regroupe {pairs['n']} paires, avec les mêmes diagnostics.</p>
{direct}
<p>La porte passe de 10 à 6 m. Les trois mesures sur l’obstacle chronomètrent uniquement la validation qui suit le changement.
La dernière ligne mesure le jeu de travail de chaque CLI après le premier contrôle, cache inclus.</p>
<h2>Première validation des six scènes</h2>
<p>Le seuil teste son ouverture et la travée 17 le passage de la palette. Le bras, la station, l’atelier et la soute vérifient tous leurs trajets.</p>
{others}
<h2 id="cas">{len(cases)} contrôles de cohérence</h2>
<p>Les diagnostics ont été comparés au recalcul intégral et à l’exécutable du lot 7.
Un cas en conflit confirme un défaut introduit volontairement. Les zones de contrôle sont conservatrices.
Le nombre d’objets indique les formes de collision nouvelles, modifiées ou retirées. Les requêtes sur un seul trajet portent sur ce trajet uniquement.</p>
{changes}
<footer><a href="controle.json">Scénarios et échantillons alternés</a> · <a href="../Bilan/mesures.json">Mesures du lot 8</a> · <a href="../Lot7/mesures.json">Mesures du lot 7</a></footer>
</main></body></html>"""
    (path/"Comparaison.html").write_text(doc,encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out",type=Path)
    parser.add_argument("--runs",type=int,default=30)
    parser.add_argument("--render",action="store_true")
    args=parser.parse_args()
    path=args.out.resolve()
    check(path.parent==ROOT and args.runs>=20,"Output must sit alongside Bilan, with at least 20 pairs")
    old,new=[read(ROOT/d/"mesures.json") for d in ("Lot7","Bilan")]
    compare(old,new)
    first,second=[p/"bin/meshshade-cli.exe" for p in (ROOT/"Lot7",ROOT)]
    check(sha(first)==old["cli_sha256"] and sha(second)==new["cli_sha256"],"Incorrect builds")
    if not args.render:
        check(not path.exists(),"Choose a new output directory")
        source=sources(ROOT/"Projets")["Confluence"]
        cases=verify(second,first,source)
        experiment=paired(first,second,source,args.runs)
        path.mkdir()
        write(path/"controle.json",dict(cases=cases,paired=experiment))
    render(old,new,path)
    print("OK",path/"Comparaison.html")


if __name__=="__main__":
    main()
