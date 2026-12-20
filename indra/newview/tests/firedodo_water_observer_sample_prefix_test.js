// SPDX-License-Identifier: LGPL-2.1-only
// Copyright (C) 2025-2026 Wildfire contributors (Jamidess, Jasmine Ocean)
// Offline structural check of only the first three sceneColor samples.
// Not a DXBC interpreter: unsupported instructions fail; no float algebra,
// tolerance, commutative reordering or whole-shader/runtime equivalence.
"use strict";
const fs=require("node:fs"),path=require("node:path"),assert=require("node:assert/strict");
const nodes=[],intern=new Map();
function node(op,args){
 const key=JSON.stringify([op,args]);
 if(!intern.has(key)){intern.set(key,nodes.length);nodes.push([op,args]);}
 return intern.get(key);
}
function argsOf(text){
 const args=[];let depth=0,start=0;
 for(let i=0;i<text.length;++i){
  if("([".includes(text[i]))++depth;
  if(")]".includes(text[i]))--depth;
  if(text[i]===","&&!depth){args.push(text.slice(start,i).trim());start=i+1;}
 }
 assert.equal(depth,0,"balanced operands");args.push(text.slice(start).trim());return args;
}
function analyze(lines){
 let state=new Map(),stack=[],samples=[];
 function read(arg,lane){
  if(arg[0]==="-")return node("neg",[read(arg.slice(1),lane)]);
  if(arg.startsWith("l(")){const values=arg.slice(2,-1).split(",").map(x=>x.trim());return node("literal",[values.length===1?values[0]:values[lane]]);}
  const m=arg.match(/^(r\d+|v\d+|cb\d+\[\d+\]|t\d+|s\d+)\.?([xyzw]*)$/);if(!m)throw Error("Unsupported operand "+arg);
  const component=m[2]?m[2].length===1?m[2]:m[2][lane]:"xyzw"[lane],key=m[1]+"."+component;
  return m[1][0]==="r" ? state.get(key)??node("undef",[key]):node("input",[key]);
 }
 for(const full of lines){
  const line=full.trim();if(!line||line.startsWith("//")||line.startsWith("dcl_"))continue;
  if(line==="else"){const f=stack.at(-1);if(!f||f.then)throw Error("Invalid else");f.then=state;f.inElse=true;state=new Map(f.before);continue;}
  if(line==="endif"){if(!stack.length)throw Error("Invalid endif");const f=stack.pop(),a=f.then??state,b=f.then?state:f.before,merged=new Map();for(const k of new Set([...a.keys(),...b.keys()])){const x=a.get(k)??node("undef",[k]),y=b.get(k)??node("undef",[k]);merged.set(k,x===y?x:node("phi",[f.condition,x,y]));}state=merged;continue;}
  const flow=line.match(/^(if_nz|if_z)\s+(.+)$/);if(flow){stack.push({condition:node(flow[1],[read(flow[2],0)]),before:new Map(state)});continue;}
  const m=line.match(/^(.+?)\s+((?:r|o)\d+\.[xyzw]+,.*)$/);if(!m)throw Error("Unsupported line "+line);
  const op=m[1],args=argsOf(m[2]),dest=args[0].match(/^([ro]\d+)\.([xyzw]+)$/),pending=[],source=args.slice(1);
  for(const ch of dest[2]){
   const lane="xyzw".indexOf(ch);let value;
   if(op.startsWith("sample_")){const view=source[1].match(/^(t\d+)\.([xyzw]+)$/),coords=[read(source[0],0),read(source[0],1)],channel=view[2][lane],extra=source.slice(2).map(x=>read(x,0));value=node(op,[node("resource",[view[1]]),node("channel",[channel]),...coords,...extra]);if(view[1]==="t2")samples.push({channel,coords,extra,path:stack.map(f=>[f.condition,!!f.inElse])});}
   else if(op.startsWith("ld_structured")){const view=source[2].match(/^(t\d+)\.([xyzw]+)$/);value=node(op,[read(source[0],0),read(source[1],0),node("resource",[view[1]]),node("channel",[view[2][lane]])]);}
   else if(op==="dp3"||op==="dp4")value=node(op,source.flatMap(x=>Array.from({length:op==="dp3"?3:4},(_,i)=>read(x,i))));
   else if(op==="mov")value=read(source[0],lane);
   else if(["add","mad","mad_sat","mul","div","rsq","sqrt","max","min","lt","ult","ieq","and","ftou","iadd","imad","movc","mul_sat"].includes(op))value=node(op,source.map(x=>read(x,lane)));
   else throw Error("Unsupported opcode "+op);
   pending.push([dest[1]+"."+ch,value]);
  }pending.forEach(([k,v])=>state.set(k,v));if(samples.length===3)return samples;
 }throw Error("Missing 3 color samples");
}
function prefix(text){
 const lines=text.split(/\r?\n/),at=lines.findIndex(x=>/^sample_/.test(x.trim()));
 assert.ok(at>0,"sample-first compiled instruction stream required");
 // Fail if a future compiler inserts an executable instruction before sampling.
 assert.match(lines[at-1].trim(),/^dcl_/,"first sample must immediately follow declarations");
 return lines.slice(at);
}
function checked(lines){
 const samples=analyze(lines),seen=new Set();
 function visit(id){
  if(seen.has(id))return;seen.add(id);assert.notEqual(nodes[id][0],"undef","undefined temporary dependency");
  for(const arg of nodes[id][1])if(typeof arg==="number")visit(arg);
 }
 for(const s of samples){s.coords.forEach(visit);s.extra.forEach(visit);s.path.forEach(x=>visit(x[0]));}
 assert.equal(samples.length,3);return samples;
}
const sample=(ch)=>"sample_l_indexable(texture2d)(float,float,float,float) r1."+ch+", r0.xyxx, t2.xyzw, s4, l(0.000000)";
const toy=["mov r0.xy, v0.xyxx",sample("x"),sample("y"),sample("z")];
const expected=checked(toy);let controls=0;
assert.deepEqual(checked(toy.map(x=>x.replace(/\br(\d+)\b/g,(_,n)=>"r"+(+n+100)))),expected);++controls;
assert.notDeepEqual(checked(["add r0.xy, v0.xyxx, l(1.000000, 0.000000, 0.000000, 0.000000)",...toy.slice(1)]),expected);++controls;
assert.notDeepEqual(checked([toy[0],...toy.slice(1).map(x=>x.replace("r0.xyxx","r0.yxxx"))]),expected);++controls;
assert.notDeepEqual(checked([toy[0],...toy.slice(1).map(x=>x.replace("s4","s5"))]),expected);++controls;
assert.notDeepEqual(checked([toy[0],...toy.slice(1).map(x=>x.replace("l(0.000000)","l(1.000000)"))]),expected);++controls;
assert.notDeepEqual(checked([toy[0],"if_nz v0.x",...toy.slice(1),"endif"]),expected);++controls;
assert.throws(()=>checked(["unsupported r0.xy, v0.xyxx",...toy.slice(1)]),/Unsupported opcode/);++controls;
assert.throws(()=>checked(toy.slice(1)),/undefined temporary/);++controls;
assert.throws(()=>checked(toy.slice(0,3)),/Missing 3/);++controls;
assert.throws(()=>checked([toy[0],"else",...toy.slice(1)]),/Invalid else/);++controls;
assert.throws(()=>checked([toy[0],"endif",...toy.slice(1)]),/Invalid endif/);++controls;
assert.throws(()=>prefix("mov r0.xy, v0.xyxx\n"+sample("x")),/first sample/);++controls;
assert.equal(process.argv.length,3,"generated shader assembly directory required");
const names=["color19","detached-observer","uav-compile-only"],results={};
for(const name of names)results[name]=checked(prefix(fs.readFileSync(path.join(process.argv[2],name+".asm"),"utf8")));
assert.deepEqual(results["detached-observer"],results.color19);
assert.deepEqual(results["uav-compile-only"],results.color19);
const real=prefix(fs.readFileSync(path.join(process.argv[2],"color19.asm"),"utf8"));
assert.deepEqual(checked(real.map(x=>x.replace(/\br(\d+)\b/g,(_,n)=>"r"+(+n+100)))),results.color19);++controls;
console.log("PASS observerSamplePrefix=1 variants=3 samples=3 exactStructuralUvAndSamplerAndLodAndBranch=1 selfControls="+controls+" undefinedDependencies=0 runtimeReplay=0 fullShaderEquivalence=0");
