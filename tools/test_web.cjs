const fs=require('fs'),vm=require('vm'),assert=require('assert');
const source=fs.readFileSync(require('path').join(__dirname,'../src/attitude_web.cpp'),'utf8');
const page=source.split('R"HTML(')[1].split(')HTML"')[0],js=page.split('<script>')[1].split('</script>')[0];
let texts=[],rotations=[],arcs=[],request;
const ctx=new Proxy({}, {get:(_,key)=> (...args)=>{if(key==='fillText')texts.push(args[0]);if(key==='rotate')rotations.push(args[0]);if(key==='arc')arcs.push(args);},set:()=>true});
const nodes={};for(const m of page.matchAll(/id="([^"]+)"/g))nodes[m[1]]={value:'0',checked:false,textContent:'',getContext:()=>ctx};
const data={style:0,valid:true,pitch:8,roll:20,turnRate:3,slip:6,calibrating:false,demo:false,battery:80,brightness:200,rotation:0};
const sandbox={document:{getElementById:id=>{assert(nodes[id],id);return nodes[id]}},Date,Math,URLSearchParams,AbortSignal,setTimeout:()=>{},fetch:async(path,options)=>{if(options?.method==='POST')request=options.body;return {ok:true,json:async()=>({...data})}}};
vm.createContext(sandbox);vm.runInContext(js,sandbox);
(async()=>{
 await new Promise(r=>setImmediate(r));
 data.touchDiagnostics={polls:30,readFailures:2,maxGapMs:300,maxFrameMs:280,lastContacts:1};
 await vm.runInContext('refresh()',sandbox);
 assert(nodes.touchStatus.textContent.includes('30 checks'));
 assert(nodes.touchStatus.textContent.includes('2 read errors'));
 assert(nodes.touchStatus.textContent.includes('300 ms'));
 data.updateStatus='available';data.latestVersion='0.2.0';
 await vm.runInContext('refresh()',sandbox);
 assert(nodes.updateStatus.textContent.includes('0.2.0'));
 assert.equal(nodes.releaseLink.hidden,false);
 data.updateStatus='current';
 await vm.runInContext('refresh()',sandbox);
 assert.equal(nodes.releaseLink.hidden,true);
 assert.equal(nodes.updateStatus.textContent,'Firmware is up to date.');
 for(let style=0;style<8;style++){
  data.style=style;await vm.runInContext('refresh()',sandbox);
  assert.equal(nodes.label1.textContent,'Pitch');
  nodes.style.value=String(style);nodes.brightness.value='200';nodes.rotation.value='0';
  await nodes.settings.onsubmit({preventDefault(){}});assert.equal(request.get('style'),String(style));
 }
 data.style=4;data.roll=30;data.turnRate=0;data.slip=0;await vm.runInContext('refresh()',sandbox);
 rotations=[];arcs=[];vm.runInContext('draw()',sandbox);assert(Math.abs(rotations[0]-Math.PI/6)<1e-6);assert(arcs.some(a=>a[0]===240&&a[1]===273));
 // Rate and apparent-force fields must not move either indicator.
 data.turnRate=-100;data.slip=-20;await vm.runInContext('refresh()',sandbox);rotations=[];arcs=[];vm.runInContext('draw()',sandbox);assert(Math.abs(rotations[0]-Math.PI/6)<1e-6);assert(arcs.some(a=>a[0]===240&&a[1]===273));
 data.roll=-30;await vm.runInContext('refresh()',sandbox);rotations=[];arcs=[];vm.runInContext('draw()',sandbox);assert(rotations[0]<0);assert(arcs.some(a=>a[0]===120&&a[1]===273));
 data.roll=0;data.pitch=25;await vm.runInContext('refresh()',sandbox);rotations=[];arcs=[];vm.runInContext('draw()',sandbox);assert(rotations[0]===0);assert(arcs.some(a=>a[0]===180&&a[1]===273));
 data.valid=false;await vm.runInContext('refresh()',sandbox);texts=[];vm.runInContext('draw()',sandbox);assert(texts.includes('TILT DATA UNAVAILABLE'));assert.equal(nodes.pitch.textContent,'—');
 data.valid=true;data.demo=true;await vm.runInContext('refresh()',sandbox);texts=[];vm.runInContext('draw()',sandbox);assert(texts.includes('DEMO'));
 vm.runInContext('receivedAt=0',sandbox);texts=[];vm.runInContext('draw()',sandbox);assert(texts.includes('TILT DATA UNAVAILABLE'));
 console.log('Web UI: eight styles, saved selection, roll-driven plane and ball, unavailable/stale data and demo label passed.');
})().catch(e=>{console.error(e);process.exitCode=1});
