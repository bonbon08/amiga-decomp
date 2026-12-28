"""Eigenstaendige HTML-Seite zum Durchsuchen roher Bitplanes."""
from __future__ import annotations

import base64
import html
import json

from .gfx import find_copperlists

PAGE = r"""<!DOCTYPE html>
<html lang="de"><head><meta charset="utf-8"><title>Bitplanes: __TITLE__</title>
<style>
body{font:14px system-ui,sans-serif;margin:0;display:flex;height:100vh;background:#1c1f24;color:#e4e6ea}
form{width:250px;padding:16px;box-sizing:border-box;overflow:auto;background:#262a31;flex:none}
label{display:block;margin:0 0 10px}input,select,button{width:100%;box-sizing:border-box;font:inherit;padding:4px;
background:#1c1f24;color:inherit;border:1px solid #59606c;border-radius:4px}input[type=range]{padding:0}
main{flex:1;overflow:auto;padding:16px}canvas{image-rendering:pixelated;background:#000}
h1{font-size:15px;margin:0 0 12px;overflow-wrap:anywhere}p{color:#aeb4bf;font-size:12px}
#pal{display:flex;flex-wrap:wrap;margin:0 0 10px}#pal i{width:20px;height:20px}
</style></head><body>
<form onsubmit="return false"><h1>__TITLE__</h1>
<label>Offset (hex)<input id="off" value="0"></label>
<label>Position<input id="pos" type="range" min="0" step="2" value="0"></label>
<label>Breite in Pixeln<input id="w" type="number" min="8" max="2048" step="8" value="320"></label>
<label>Höhe<input id="h" type="number" min="1" max="4096" value="256"></label>
<label>Planes<input id="d" type="number" min="1" max="8" value="1"></label>
<label>Anordnung<select id="lay"><option value="p">Planes hintereinander</option>
<option value="i">Zeilenweise verschachtelt</option></select></label>
<label>Palette<select id="ps"></select></label><div id="pal"></div>
<label>Zoom<input id="z" type="number" min="1" max="8" value="2"></label>
<button id="save" type="button">PNG speichern</button>
<p>Tasten (außerhalb der Felder): Pfeil auf/ab = eine Zeile, Bild auf/ab = eine Bildhöhe,
Pfeil links/rechts = 2 Bytes, +/− = Breite um 16.</p>
<p id="cmd"></p></form><main><canvas id="c"></canvas></main>
<script>
const D=Uint8Array.from(atob("__DATA__"),c=>c.charCodeAt(0)),P=__PALS__;
const $=i=>document.getElementById(i),num=(i,a,b)=>Math.min(b,Math.max(a,parseInt($(i).value)||a));
P.forEach((p,i)=>$("ps").add(new Option(p.name,i)));$("pos").max=Math.max(0,D.length-2);
let off=0;
function draw(){
 const w=num("w",8,2048),h=num("h",1,4096),d=num("d",1,8),il=$("lay").value=="i",rb=Math.ceil(w/16)*2;
 let pal=P[$("ps").value].colors;
 if(!pal){const n=(1<<d)-1;pal=[...Array(n+1)].map((_,i)=>Array(3).fill(Math.round(i*255/n)))}
 const c=$("c");c.width=w;c.height=h;c.style.width=w*num("z",1,8)+"px";
 const g=c.getContext("2d"),im=g.createImageData(w,h);
 for(let y=0,o=0;y<h;y++)for(let x=0;x<w;x++,o+=4){let v=0;
  for(let p=0;p<d;p++){const a=off+(il?(y*d+p):(p*h+y))*rb+(x>>3);if((D[a]||0)>>(7-(x&7))&1)v|=1<<p}
  const q=pal[v]||[255,0,255];im.data[o]=q[0];im.data[o+1]=q[1];im.data[o+2]=q[2];im.data[o+3]=255}
 g.putImageData(im,0,0);
 $("pal").innerHTML=pal.slice(0,1<<d).map(q=>`<i style="background:rgb(${q})"></i>`).join("");
 $("cmd").textContent=`amidecomp planes DATEI -W ${w} -H ${h} -d ${d} --offset 0x${off.toString(16)}`+
  (il?" --interleaved":"")+(P[$("ps").value].offset!=null?` --copper 0x${P[$("ps").value].offset.toString(16)}`:"");
}
function go(n){off=Math.max(0,Math.min(D.length-2,n));$("off").value=off.toString(16);$("pos").value=off;draw()}
$("off").onchange=()=>go(parseInt($("off").value,16)||0);$("pos").oninput=()=>go(+$("pos").value);
["w","h","d","lay","ps","z"].forEach(i=>$(i).oninput=draw);
$("save").onclick=()=>{const a=document.createElement("a");a.href=$("c").toDataURL();a.download="planes_"+off.toString(16)+".png";a.click()};
addEventListener("keydown",e=>{if(/INPUT|SELECT/.test(e.target.tagName))return;
 const w=num("w",8,2048),d=num("d",1,8),row=Math.ceil(w/16)*2*($("lay").value=="i"?d:1);
 const m={ArrowDown:row,ArrowUp:-row,PageDown:row*num("h",1,4096),PageUp:-row*num("h",1,4096),ArrowRight:2,ArrowLeft:-2}[e.key];
 if(m){go(off+m);e.preventDefault()}
 else if(e.key=="+"||e.key=="-"){$("w").value=Math.max(16,w+(e.key=="+"?16:-16));draw()}});
draw();
</script></body></html>
"""


def build(data: bytes, title: str) -> str:
    pals: list[dict] = [{"name": "Graustufen", "colors": None}]
    seen = set()
    for c in find_copperlists(data):
        key = tuple(c.palette)
        if key not in seen:
            seen.add(key)
            pals.append({"name": f"Copperliste 0x{c.offset:x} ({len(c.palette)} Farben)",
                         "colors": c.palette, "offset": c.offset})
    # DATA zuletzt ersetzen, damit nichts in den Nutzdaten ersetzt wird
    return (PAGE.replace("__TITLE__", html.escape(title))
            .replace("__PALS__", json.dumps(pals))
            .replace("__DATA__", base64.b64encode(data).decode()))
