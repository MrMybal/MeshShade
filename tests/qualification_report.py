# SPDX-License-Identifier: GPL-3.0-or-later
"""Render the acceptance observations without recomputing or adjusting samples."""
import csv
from html import escape
import json
from pathlib import Path
import sys

LABELS = {"Transit-0-10m":"Seuil de transit", "Travee-17":"Travée 17", "Escale":"Bras Escale",
          "Confluence":"Station complète", "Atelier":"Atelier", "Soute":"Soute"}
METRICS = {
    "open_ms":"Ouverture", "validation_ms":"Validation", "save_ms":"Sauvegarde",
    "frame_ms":"Image", "orbit_ms":"Rotation", "door_ms":"Porte", "preview_ms":"Aperçu SDK",
    "rss_mib":"Mémoire",
}
CAPTIONS = {
    "Seuil":("Porte de 10 m", "Repères masqués"),
    "Conflit":("Porte de 6 m", "Gabarit visible et conflit attendu"),
    "Livraison":("Quai Escale", "Charge à destination"),
    "Vol":("Hangar central", "Vaisseau en vol"),
    "Etages":("Atelier", "Niveaux séparés de 4 m à l’écran"),
    "Arrimage":("Soute", "Palette à l’arrivée"),
}


def num(v):
    return f"{v:,.2f}".replace(","," ").replace(".",",")


def integer(v):
    return f"{v:,}".replace(","," ")


STYLE = """
*{box-sizing:border-box}
:root{color-scheme:light;--ink:#172d38;--muted:#526874;--teal:#086d68;--line:#d6e0e1}
body{margin:0;color:var(--ink);font:16px/1.53 'Segoe UI',sans-serif;background:#f4f6f5}
main,header>div{max-width:1220px;margin:auto;padding:0 40px}
header{background:#132d3b;color:white;padding:38px 0 32px;border-top:6px solid #56d3bb}
header p{color:#c6d9e3;margin:0} header b{color:#86e5ce;letter-spacing:2px;font-size:13px}
h1{font-size:clamp(29px,4vw,47px);line-height:1.12;letter-spacing:-.03em;margin:10px 0 15px}
h2{font-size:25px;line-height:1.18;margin:36px 0 10px;letter-spacing:-.02em}
h3{font-size:17px;margin:0}p{margin:9px 0;color:var(--muted)}
nav{display:flex;flex-wrap:wrap;gap:12px 26px;margin-top:24px}
a{color:var(--teal);font-weight:600;text-underline-offset:3px}
nav a{color:white;font-size:14px}
.stats{display:grid;grid-template-columns:repeat(3,1fr);background:white;border-bottom:1px solid var(--line)}
.stats div{padding:18px 22px}.stats strong{font-size:27px;color:var(--teal);display:block;font-variant-numeric:tabular-nums}
.panel,details,figure{background:white;border:1px solid var(--line);border-radius:8px;overflow:hidden}
.panel{overflow:auto;margin:15px 0}
table{width:100%;border-collapse:collapse;font-size:14px;font-variant-numeric:tabular-nums}
th,td{text-align:right;white-space:nowrap;padding:11px 12px;border-bottom:1px solid #e6eced}
th{font-size:13px;background:#e8eff0} td:first-child,th:first-child,.left td,.left th{text-align:left}
tbody tr:hover{background:#f2fafa}td strong{display:block}td small{font-size:13px;color:var(--muted)}
table:not(.left) td:first-child{font-weight:600}tr:last-child td{border-bottom:0}
details{margin:16px 0;padding:16px 20px}
summary{font-weight:650;cursor:pointer;color:var(--teal)}
.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:15px;margin-top:16px}
figure{margin:0}figure img{display:block;width:100%;aspect-ratio:1440/880}
figcaption{padding:15px}figcaption p{margin:4px 0 7px;font-size:14px}
code,.mono{font:13px Consolas,monospace}
.ok{color:var(--teal);font-weight:600}.neg{color:#985400;font-weight:600}
.bar{height:9px;width:100%;background:#c9e8e4;display:block;border-radius:4px}
.bar>i{background:#0b847b;display:block;height:100%;border-radius:4px}
.chart{padding:20px;display:grid;gap:12px;font-variant-numeric:tabular-nums}
.chart label{font-size:14px;font-weight:600}select{font:inherit;margin-left:10px;padding:4px 10px;border:1px solid #aebfc0;border-radius:6px}
.row{display:grid;grid-template-columns:160px 1fr 150px;align-items:center;font-size:14px;gap:12px}
.row span:last-child{text-align:right}
footer{padding:22px 0 50px;color:var(--muted);font-size:14px}
@media(max-width:850px){.grid{grid-template-columns:repeat(2,1fr)}main,header>div{padding:0 18px}.stats div{padding:12px}.stats{font-size:14px}}
@media(max-width:590px){.grid,.stats{grid-template-columns:1fr}.stats div{display:flex;align-items:center;gap:14px}.stats strong{font-size:21px}.row{grid-template-columns:1fr 1fr}.row div{grid-column:1/3;grid-row:2}.chart{gap:18px}}
@media print{body{background:white}nav,.chart{display:none}header{color:var(--ink);background:white}header p,header b{color:var(--ink)}table,th,td,td small{font-size:10px;padding:5px 3px}figure,table,.stats{break-inside:avoid}.panel{overflow:visible}main,header>div{padding:0}}
"""


def table(heads,rows,style=""):
    cols = "".join(f"<th>{h}</th>" for h in heads)
    return (f'<div class="panel"><table class="{style}"><thead><tr>{cols}</tr></thead><tbody>'
            + "".join("<tr>"+"".join(f"<td>{cell}</td>" for cell in row)+"</tr>" for row in rows)
            + "</tbody></table></div>")


def chart(timings):
    keys = ["validation_ms","open_ms","save_ms","frame_ms","door_ms","preview_ms","orbit_ms","rss_mib"]
    options = "".join(f'<option value="{k}">{METRICS[k]}</option>' for k in keys)
    html = ['<div class="panel chart"><label>Comparer<select onchange="for(const g of this.closest(\'.chart\').querySelectorAll(\'[data-kind]\'))g.hidden=g.dataset.kind!==this.value">'+options+"</select></label>"]
    for i,k in enumerate(keys):
        data = [(LABELS[n],t[k]) for n,t in timings.items() if k in t]
        peak = max(m["p95"] for _,m in data) or 1
        unit = "Mio" if k=="rss_mib" else "ms"
        html.append(f'<section data-kind="{k}" {"hidden" if i else ""}>')
        for label,m in data:
            high,mid = m["p95"],m["median"]
            html.append(f'<div class="row"><span>{label}</span><div><span class="bar" style="width:{100*high/peak:.3f}%"><i style="width:{100*mid/(high or 1):.3f}%"></i></span></div><span>{num(mid)} / {num(high)} {unit}</span></div>')
        html.append('</section>')
    return "".join(html)+'</div>'

def combine(out, first, second):
    from qualification import check, read, sha, summarize, write
    folders = [p.resolve() for p in (first,second)]
    check(folders[0]!=folders[1] and all(p.parent==out.resolve().parent for p in folders),
          "Choose distinct runs next to the new output directory")
    a,b = [read(p/"mesures.json") for p in folders]
    check(a["complete"] and "series" not in a, "Expected two original runs")
    check(all(a.get(k)==b.get(k) for k in set(a)|set(b) if k not in ("timings","started_utc")),
          "Incompatible builds, hardware, projects, diagnostics or GLBs")
    for folder in folders:
        for record in a["exports"]:
            check(sha(folder/(record["label"]+".glb"))==record["sha256"], "Export changed")
    result = dict(a, series=[dict(folder=p.name,started_utc=d["started_utc"])
                             for p,d in zip(folders,(a,b))],timings={})
    check(a["timings"].keys()==b["timings"].keys(),"Projects differ")
    for name,metrics in a["timings"].items():
        other = b["timings"][name]
        check(metrics.keys()==other.keys(),"Metrics differ")
        merged = result["timings"][name] = {}
        for key,x in metrics.items():
            y = other[key]
            check(len(x["samples"])==len(y["samples"])==x["n"]==y["n"],"Mismatched samples")
            merged[key] = summarize(x["samples"]+y["samples"])
            merged[key]["series"] = [[r["median"],r["p95"]] for r in (x,y)]
    out.mkdir(parents=True,exist_ok=False)
    write(out/"mesures.json",result)
    render(out)


def comparison(data):
    if not data.get("series"):
        return ""
    links = " · ".join(f'<a href="../{escape(s["folder"])}/Recette.html">Série {i+1}</a>'
                       for i,s in enumerate(data["series"]))
    rows = []
    for key,v in data["timings"]["Confluence"].items():
        rows.append([METRICS[key]+(" (Mio)" if key=="rss_mib" else " (ms)"),
                     *[num(x) for pair in v["series"] for x in pair]])
    return f"""<h2>Variabilité sur la station</h2>
<p>Deux séries ont été réalisées sur le même poste, en utilisation partagée. Les autres applications sont restées ouvertes.
Les chiffres ci-dessus utilisent tous les échantillons des deux séries. Ouvrir les relevés individuels pour examiner les six scènes.</p>
<p>{links}</p>
{table(["Station complète","Médiane 1","P95 série 1","Médiane 2","P95 série 2"],rows)}"""


def render(out):
    data = json.loads((out/"mesures.json").read_bytes())
    if not data.get("complete"):
        raise ValueError("Incomplete acceptance run")
    timings, cases, exports = data["timings"], data["cases"], data["exports"]
    failed = sum(bool(r["blocked"]) for r in cases)
    tags = {"clear":("ok","Libre"), "conflict":("neg","Défaut attendu"), "not_run":("","Sans plan")}
    stats = []
    with (out/"mesures.csv").open("w",encoding="utf-8-sig",newline="") as stream:
        writer = csv.writer(stream,delimiter=";")
        writer.writerow(["projet","mesure","unite","n","mediane","p95"])
        for name,metrics in timings.items():
            row = [LABELS[name]]
            for key in METRICS:
                v = metrics.get(key)
                if v is None:
                    row.append("—")
                    continue
                writer.writerow([name,key,"Mio" if key=="rss_mib" else "ms",v["n"],
                                 str(v["median"]).replace(".",","),str(v["p95"]).replace(".",",")])
                row.append(f'<strong>{num(v["median"])}</strong><small>{num(v["p95"])}</small>')
            stats.append(row)
    numbered = []
    for r in cases:
        b = r["budget"]
        style,label = tags[r["state"]]
        numbered.append([str(r["lot"]),escape(r["name"]),f'v{r["version"]}',str(r["objects"]),
                         integer(b["unique_meshes"]),integer(b["triangles"]),
                         f'<span class="{style}">{label}</span>',"<br>".join(map(escape,r["blocked"])) or "—"])
    series = data.get("series",[])
    prefix = "../"+escape(series[0]["folder"])+"/" if series else ""
    repeated = ("Deux séries · 60 mesures par opération CLI, 120 images en rotation et 80 déplacements par porte."
                if series else f'Une série · {data["runs"]} mesures par opération CLI, 60 images en rotation et 40 déplacements par porte.')
    gallery = []
    for r in exports:
        k = r["label"]
        title, note = CAPTIONS[k]
        gallery.append(f"""<figure><a href="{prefix}{k}.png"><img loading="lazy" src="{prefix}{k}.png" alt="{title}"></a>
        <figcaption><h3>{title}</h3><p>{note}<br>{r['display']['display_objects']} objets dans la vue · {r['objects']} dans le projet</p>
        <a href="{prefix}{k}.glb">GLB · {integer(r['triangles'])} triangles</a></figcaption></figure>""")
    machine = " · ".join(escape(data[k]) for k in ("gpu","cpu","system"))
    doc = f"""<!doctype html>
<html lang="fr"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<title>MeshShade · Recette du lot 7</title><style>{STYLE}</style></head>
<body><header><div><b>MESHSHADE &nbsp; / &nbsp; LOT 07</b>
<h1>Recette et performances</h1>
<p>{machine}</p>
<nav><a href="#perf">Mesures</a><a href="#exports">Exports 3D</a><a href="#projets">Projets</a>
<a href="mesures.csv">Synthèse CSV</a><a href="mesures.json">Échantillons JSON</a></nav></div></header>
<main><div class="stats"><div><strong>{len(cases)} / {len(cases)}</strong>projets rouverts et contrôlés</div>
<div><strong>{failed} / {failed}</strong>défauts attendus retrouvés</div>
<div><strong>{len(exports)} / {len(exports)}</strong>exports identiques au témoin</div></div>
<h2 id="perf">Du seuil à la station complète</h2>
<p>{repeated} La barre foncée indique la médiane. La partie claire s’étend jusqu’au 95ᵉ percentile. Les durées sont en millisecondes et la mémoire en Mio.</p>
{chart(timings)}
<p>La première ligne de chaque cellule donne la médiane, la seconde le 95ᵉ percentile. Un tiret indique une fonction sans objet pour ce projet.</p>
{table(["Projet",*METRICS.values()],stats)}
{comparison(data)}
<details open><summary>Protocole et limites</summary>
<p><b>Fichiers et contrôles.</b> Pour chaque projet et chaque série, un processus CLI dédié exécute deux cycles de chauffe puis {data["runs"]} relevés. Le temps inclut l’aller-retour par le SDK local. Chaque ouverture part d’une scène vide. Le cache disque reste actif. La sauvegarde écrit un nouveau projet binaire à chaque passage. La mémoire est la taille du jeu de travail du processus CLI après ouverture, hors éditeur et mémoire vidéo.</p>
<p><b>Validation.</b> Le seuil vérifie une ouverture. La travée 17 vérifie le passage du chargement par balayage de son gabarit dans la géométrie de fabrication. Les autres projets vérifient leurs parcours complets. La colonne « Aperçu SDK » mesure la préparation d’une porte de 6 m avec ses diagnostics et le retour des géométries modifiées.</p>
<p><b>Éditeur.</b> Vulkan en rastérisation, 1 440 × 880, sans capture pendant la mesure. Pour chaque série, la colonne « Image » couvre 60 images pendant la rotation après 20 images de démarrage. « Rotation » mesure le délai depuis l’injection du mouvement et « Porte » les 40 déplacements successifs du montant, jusqu’au retour de la présentation Vulkan. Ce délai exclut le matériel d’entrée et le balayage du moniteur.</p>
<p><b>Lecture.</b> La médiane est la valeur centrale et le P95 le rang supérieur de 0,95 × N, sans interpolation. Il s’agit d’un relevé sur une machine. Aucun budget de performance n’a été imposé.</p></details>
<h2 id="exports">Ce qui reste dans la vue</h2>
<p>Chaque GLB issu de l’éditeur est identique octet pour octet à celui que la CLI exporte après ouverture du même document. Les palettes de démonstration, le vaisseau, les guides et la séparation visuelle des niveaux restent hors des exports. Cliquer sur une image pour l’agrandir.</p>
<div class="grid">{"".join(gallery)}</div>
<h2 id="projets">Les six lots en contrôle</h2>
<p>Les documents de fabrication v12 conservent leur comportement sans plan. Une porte fermée a bloqué la palette et la version ouverte l’a laissée passer. Sur la station, la transaction invalide a préservé la révision, le diagnostic et l’historique. Sur le seuil, l’aperçu à 6 m a été retenu malgré l’arrivée tardive de celui à 10 m.</p>
{table(["Lot","Projet","Format","Objets","Maillages uniques","Triangles","Diagnostic","Parcours ou porte"],numbered,"left")}
<footer>Exécution du {escape(data["started_utc"])} · Python {escape(data["python"])} · Mesures locales · Z vertical dans MeshShade et Y vertical dans les GLB.</footer></main></body></html>"""
    (out/"Recette.html").write_text(doc, encoding="utf-8")


if __name__=="__main__":
    if len(sys.argv)==2:
        render(Path(sys.argv[1]))
    elif len(sys.argv)==5 and sys.argv[1]=="--merge":
        combine(*map(Path,sys.argv[2:]))
    else:
        raise SystemExit("qualification_report.py FOLDER | --merge NEW_DIR FIRST_RUN SECOND_RUN")
