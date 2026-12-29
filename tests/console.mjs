// 在离线环境里跑真正的控制台：从 web_assets.h 解出页面，用自己的迷你 DOM 跑
// app.js / gallery.js / upload.js / init.js，HTTP 用固定装置代替。
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {gunzipSync} from 'node:zlib';
import vm from 'node:vm';
import {page} from '../tools/pack-web.mjs';

const root = new URL('../GDEY075Z08_Standalone/',import.meta.url);
const assets = readFileSync(new URL('web_assets.h',root),'utf8');
const bytes = Buffer.from(Array.from(assets.matchAll(/0x([0-9a-f]{2})/g),m=>parseInt(m[1],16)));
const html = gunzipSync(bytes).toString();

// ---- 解包完整性 ----
assert(!/<script src=|<link rel="stylesheet"/.test(html),'页面里还留着外链资源');
const blocks = [...html.matchAll(/<script>\n([\s\S]*?)<\/script>/g)].map(m=>m[1]);
assert.equal(blocks.length,4,'应内联 4 段脚本（app/gallery/upload/init）');
assert(html.includes('<style>')&&html.includes('</style>'));
assert.equal(html,page());
assert(bytes.length<48063,'控制台传输量超过原始页面');
console.log('PASS: packed console '+Buffer.byteLength(html)+' bytes, gzip '+bytes.length+' bytes, 4 inline scripts');

// ---- 迷你 DOM ----
class ClassList {
  constructor(){this.set=new Set()}
  add(...c){c.forEach(x=>this.set.add(x))}
  remove(...c){c.forEach(x=>this.set.delete(x))}
  toggle(c,on){if(on===undefined)on=!this.set.has(c);on?this.set.add(c):this.set.delete(c);return on}
  contains(c){return this.set.has(c)}
  get value(){return [...this.set].join(' ')}
}
class Node {
  constructor(tag='div',id=''){
    this.tagName=tag.toUpperCase();this.id=id;this.children=[];this.parentNode=null;
    this.attrs={};this.handlers={};this.classList=new ClassList();
    this.dataset=new Proxy({},{set:(target,key,value)=>Reflect.set(target,key,String(value))});
    this.style={setProperty(k,v){this[k]=v}};this.hidden=false;this.value='';this.text='';
    this.disabled=false;this.open=false;this.isConnected=true;this.width=0;this.height=0;
  }
  get className(){return this.classList.value}
  set className(v){this.classList.set=new Set(String(v).split(/\s+/).filter(Boolean))}
  get childElementCount(){return this.children.length}
  get firstChild(){return this.children[0]}
  get firstElementChild(){return this.children[0]}
  get lastElementChild(){return this.children[this.children.length-1]}
  get textContent(){return this.text}
  set textContent(v){this.text=String(v);this.children.forEach(c=>{c.parentNode=null});this.children=[]}
  get innerHTML(){return this.html||''}
  set innerHTML(v){this.html=String(v);this.text='';this.children=[]}
  append(...nodes){for(const n of nodes){if(n==null)continue;
    const node=(n&&(n.tagName||n.nodeType))?n:new Text(String(n));
    node.parentNode=this;this.children.push(node)}}
  appendChild(n){n.parentNode=this;this.children.push(n);return n}
  replaceChildren(...nodes){this.children=[];this.append(...nodes)}
  remove(){if(this.parentNode)this.parentNode.children=this.parentNode.children.filter(c=>c!==this)}
  setAttribute(k,v){this.attrs[k]=String(v);if(k==='id')this.id=String(v);
    if(k==='class')this.className=v;if(k==='value')this.value=String(v);
    if(k.startsWith('aria-'))this.attrs[k]=String(v)}
  getAttribute(k){if(k==='class')return this.className;if(k==='src')return this.src;return this.attrs[k]??null}
  removeAttribute(k){delete this.attrs[k]}
  addEventListener(k,f){(this.handlers[k]=this.handlers[k]||[]).push(f)}
  removeEventListener(){}
  dispatch(k,event={}){const list=this.handlers[k]||[];for(const f of list)f({target:this,currentTarget:this,preventDefault(){},stopPropagation(){},...event})}
  click(){this.dispatch('click',{})}
  focus(){}
  blur(){}
  checkValidity(){
    if(!this.value&&this.attrs.required!=null)return false;
    if(this.attrs.type!=='number')return true;
    const n=Number(this.value);
    return Number.isInteger(n)&&n>=+(this.min??this.attrs.min??0)&&n<=+(this.max??this.attrs.max??Infinity);
  }
  reportValidity(){return true}
  setCustomValidity(){}
  removeChild(n){this.children=this.children.filter(c=>c!==n);return n}
  close(){this.open=false;this.dispatch('close',{})}
  showModal(){this.open=true;this.dispatch('show',{})}
  getBoundingClientRect(){return {left:0,top:0,width:800,height:480}}
  setPointerCapture(){}
  closest(sel){let n=this;while(n){if(match(n,sel))return n;n=n.parentNode}return null}
  querySelectorAll(sel){const out=[];walk(this,n=>{if(n!==this&&match(n,sel))out.push(n)});return out}
  querySelector(sel){return this.querySelectorAll(sel)[0]||null}
  getContext(){return {
    fillRect(){},fillStyle:'',drawImage(){},save(){},restore(){},beginPath(){},rect(){},clip(){},setTransform(){},
    putImageData(){},createImageData:(w,h)=>({data:new Uint8ClampedArray(w*h*4)}),
    getImageData:(x,y,w,h)=>({data:new Uint8ClampedArray(w*h*4)})
  }}
  decode(){return Promise.resolve()}
  toDataURL(){return 'data:image/png;base64,'}
}
class Text {constructor(t){this.nodeType=3;this.text=String(t);this.parentNode=null}
  get textContent(){return this.text}set textContent(v){this.text=String(v)}}
function walk(node,fn){for(const c of node.children||[]){if(!c.tagName)continue;fn(c);walk(c,fn)}}

// 极简选择器：支持 tag、.class、#id、[attr]、[attr=val]，不做后代组合
function match(node,sel){
  if(!node.tagName)return false;
  const parts=sel.trim().match(/^([a-z]+)?((?:[.#][\w-]+|\[[^\]]+\])*)$/i);
  if(!parts)return false;
  if(parts[1]&&node.tagName!==parts[1].toUpperCase())return false;
  const rest=parts[2]||'';
  for(const token of rest.match(/[.#][\w-]+|\[[^\]]+\]/g)||[]){
    if(token[0]==='.'&&!node.classList.contains(token.slice(1)))return false;
    if(token[0]==='#'&&node.id!==token.slice(1))return false;
    if(token[0]==='['){
      const body=token.slice(1,-1),eq=body.indexOf('=');
      if(eq<0){if(node.attrs[body]==null&&node.dataset[body]==null)return false}
      else{
        const key=body.slice(0,eq),val=body.slice(eq+1).replace(/^["']|["']$/g,'');
        const actual=node.attrs[key]??node.dataset[key];
        if(String(actual)!==val)return false;
      }
    }
  }
  return true;
}

// ---- 解析 index.html ----
const body=new Node('body');
const ids=new Map();
const stack=[body];
const tagRe=/<(\/?)([a-z0-9]+)((?:\s+[^>]*?)?)(\/?)>|([^<]+)/gi;
let m;
const voidTags=new Set(['meta','link','input','br','img','hr']);
const markup=html.replace(/<(script|style)>[\s\S]*?<\/\1>/g,'');
while((m=tagRe.exec(markup))){
  if(m[5]!==undefined){
    const text=m[5].trim();
    if(text&&stack.length>1)stack[stack.length-1].append(new Text(text));
    continue;
  }
  const [,closing,tag,attrText,selfClose]=m;
  if(closing){
    if(stack.length>1)stack.pop();
    continue;
  }
  const node=new Node(tag);
  for(const a of attrText.matchAll(/([\w:-]+)(?:="([^"]*)")?/g)){
    const key=a[1],val=a[2]??'';
    if(key==='id')node.id=val;
    else if(key==='class')node.className=val;
    else if(['value','min','max'].includes(key))node[key]=val;
    else if(key==='hidden')node.hidden=true;
    else if(key==='href'){node.hash=val;node.attrs.href=val}
    else if(key.startsWith('data-')){node.dataset[key.slice(5)]=val;node.attrs[key]=val}
    else node.attrs[key]=val;
  }
  if(node.id){assert(!ids.has(node.id),'重复 id '+node.id);ids.set(node.id,node)}
  stack[stack.length-1].appendChild(node);
  if(!selfClose&&!voidTags.has(tag.toLowerCase()))stack.push(node);
}
const document={
  hidden:false,body,documentElement:new Node('html'),activeElement:null,
  getElementById:id=>ids.get(id)||body.querySelector('#'+id),
  querySelector:sel=>sel.startsWith('#')?ids.get(sel.slice(1))||null:body.querySelector(sel),
  querySelectorAll:sel=>{
    if(sel==='nav a')return ids.get('tabs').children;
    if(sel==='dialog[open]')return body.querySelectorAll('dialog').filter(d=>d.open);
    if(sel==='#pgs button')return (ids.get('pgs')?.children||[]).filter(c=>c.tagName==='BUTTON');
    if(sel==='#presets button')return (ids.get('presets')?.children||[]).filter(c=>c.tagName==='BUTTON');
    return body.querySelectorAll(sel);
  },
  createElement:tag=>new Node(tag),
  addEventListener(){}
};
const el=id=>{const n=ids.get(id);assert(n,'缺少 #'+id);return n};

// ---- 静态检查：脚本里点名的 id 必须真实存在 ----
const scripts=blocks;
const declared=new Set();
for(const s of scripts)for(const mm of s.matchAll(/^function\s+([\w$]+)/gm))declared.add(mm[1]);
const referenced=new Set();
for(const s of scripts)for(const mm of s.matchAll(/\b(?:on|click)\(\s*'([\w-]+)'/g))referenced.add(mm[1]);
for(const s of scripts)for(const mm of s.matchAll(/\$\('([\w-]+)'\)/g))referenced.add(mm[1]);
for(const s of scripts)for(const mm of s.matchAll(/\b(?:text|show|progress)\(\s*'([\w-]+)'/g))referenced.add(mm[1]);
const orphans=[...referenced].filter(id=>!ids.has(id)).sort();
assert.deepEqual(orphans,[],'脚本引用了不存在的元素: '+orphans.join(', '));
console.log('PASS: '+referenced.size+' 个脚本引用元素全部存在，'+declared.size+' 个顶层函数');

// ---- 运行环境 ----
const state={ssid:'家里 "<&>',ip:'127.0.0.1',mode:1,page:7,turn:180,rssi:-45,up:600,bright:55,pm:63,
  seq:'0,1,2,3,4,5',rev:1,gver:0,city:'北京',pay:15,cdn:'旅行',cdd:'2028-01-01',ieve:300,cur:'a.bmp',fix:'',
  sdu:100,sdt:200,free:100000,left:120,stage:0,nlv:37,busy:false,pending:false,fl:0,save:1,led:'auto',live:0};
const items=Array.from({length:83},(_,i)=>({n:i===1?"风景'照片.bmp":i+'.bmp',s:385078}));
const lev=readFileSync(new URL('levels75.h',root),'utf8');
const mode=+(lev.match(/IMG_MAP_MODE (\d+)/)||[0,0])[1];
const refs=lev.match(new RegExp((mode===2?'IMG_REF_MEAS':'IMG_REF')+'\\[\\d+\\] = \\{([^}]+)\\}'))[1]
  .split(',').map(v=>parseFloat(v));
const bands=lev.match(/IMG_ROW_F\[24\]\[86\] = \{([^]*?)\};/)[1].match(/\d+/g)
  .map(v=>Number(v).toString(16).padStart(2,'0')).join('');
const calibration={ref:refs,shadow:1,mode:2,pm:0,bands,black:18,white:169,gray:refs.map(v=>Math.round(v*255))};
let wifiReply={step:'idle'};
const requests=[];const thumbSet=new Set();const thumbsOf=()=>thumbSet.size;
let failNext=false,galleryBusy=false,galleryFault='',conflict=false;
const savedTag='"'+'f'.repeat(32)+'"';
let photoStatus=200,missingTag=false;
const shotCount=()=>requests.filter(r=>r.url.startsWith('/api/shot')).length;
const timers=[];
function fakeTimeout(fn,ms){const id=timers.length+1;timers.push({fn,ms,id});return id}
function fakeClear(id){const t=timers.find(x=>x.id===id);if(t)t.cancelled=true}
const flush=()=>new Promise(r=>setImmediate(r));
class FakeImage extends Node{
  constructor(){super('img');this.naturalWidth=800;this.naturalHeight=480}
  set src(v){this.attrs.src=v;this._src=v;
    if(v.startsWith('/api/thumb'))thumbSet.add(v.split('&')[0]);queueMicrotask(()=>this.decode().then(()=>this.onload?.()))}
  get src(){return this._src||''}
}
async function fetch(url,opts){
  requests.push({url,opts});
  if(failNext){failNext=false;return new Response('SD busy',{status:503})}
  if(url==='/api/wifi/status')return Response.json(wifiReply);
  if(url==='/api/wifi/scan')return Response.json([]);
  if(url==='/api/ref')return Response.json(calibration);
  if(url.startsWith('/api/photo?name='))return new Response(new Uint8Array(385078),{
    status:200,headers:missingTag?{}:{ETag:savedTag,'Content-Type':'image/bmp'}
  });
  if(url==='/api/photo'){
    if(photoStatus===200)state.gver++;
    return new Response('photo',{status:photoStatus});
  }
  if(url.startsWith('/api/thumb?'))return new Response(new Uint8Array(97078));
  if(url==='/api/state')return Response.json({...state});
  if(url.startsWith('/api/pages?')){
    const p=new URL(url,'http://fixture/').searchParams;
    state.pm=+p.get('mask');state.seq=p.get('seq');state.turn=+p.get('turn');
  }
  if(url.startsWith('/api/img?')){
    if(galleryBusy)return Response.json({items:null},{status:202});
    const start=+new URL(url,'http://fixture/').searchParams.get('start');
    const page={items:items.slice(start,start+40),next:start+40<items.length?start+40:undefined,
      n:items.length,used:items.length*385078,fix:state.fix,cur:state.cur,gver:state.gver};
    if(start===40){
      if(galleryFault==='version')page.gver++;
      if(galleryFault==='busy')return Response.json({items:null},{status:202});
      if(galleryFault==='duplicate')page.items[0]=items[0];
      if(galleryFault==='changed')page.n++;
      if(galleryFault==='truncated')page.items.pop();
      if(galleryFault==='loop')page.next=start;
    }
    if(start===80&&galleryFault==='size')page.items[0]={...items[start],s:1};
    return Response.json(page);
  }
  if(url==='/api/put'&&conflict){conflict=false;return new Response('file exists',{status:409})}
  if(url.startsWith('/api/del?')){
    const name=new URL(url,'http://fixture/').searchParams.get('name');
    const pos=items.findIndex(it=>it.n===name);
    assert(pos>=0);
    items.splice(pos,1);
    state.gver++;
    if(state.fix===name)state.fix='';
  }
  return new Response('OK');
}
const storage=new Map();
const ctx=vm.createContext({
  localStorage:{getItem:k=>storage.get(k),setItem:(k,v)=>storage.set(k,v)},
  document,fetch,Response,Blob,URLSearchParams,TextEncoder,AbortController,console,
  setTimeout:fakeTimeout,clearTimeout:fakeClear,setInterval:()=>1,clearInterval(){},
  Image:FakeImage,URL:{createObjectURL:()=>'blob:x',revokeObjectURL(){}},queueMicrotask,
  location:{hash:''},scrollTo(){}
});
ctx.window=ctx;
ctx.addEventListener=()=>{};
for(const [i,src] of scripts.entries())vm.runInContext(src,ctx,{filename:'script'+i+'.js'});
await flush();

// ---- 启动 ----
assert.equal(el('pgs').children.length,6,'快捷跳页应有 6 个');
assert.equal(el('picks').children.length,6,'轮播顺序应有 6 行');
assert.match(el('online').textContent,/设备在线/);
assert.equal(shotCount(),1,'启动后应取一次屏幕预览');
assert.equal(el('current').textContent,'a.bmp');
assert.equal(el('intervalText').textContent,'停留 5 分钟');
const firstShots=shotCount();
state.rev++;await ctx.poll();await flush();await flush();
assert.equal(shotCount(),firstShots+1,'rev 变化后应重新取图');
const steady=shotCount();
await ctx.poll();await flush();await flush();
assert.equal(shotCount(),steady,'rev 未变时不应重复取图');
state.rev++;await ctx.poll();await flush();await flush();
assert.equal(shotCount(),steady+1,'再次变化后应再取一次');
console.log('PASS: 启动、状态渲染、预览去重（'+shotCount()+' 次抓屏）');

const beforeTheme=requests.length;
for(const dark of [true,false]){
  el('theme').click();
  assert.equal(document.documentElement.classList.contains('dark'),dark);
  assert.equal(el('theme').getAttribute('aria-pressed'),String(dark));
  assert.equal(storage.get('ink-theme'),dark?'dark':'light');
}
assert.equal(requests.length,beforeTheme,'切换主题不访问板子');
state.ieve=91;await ctx.poll();ctx.openInterval();
assert.equal(+el('iev').value,91,'非整分钟的相框时长不能悄悄取整');
assert.equal(el('ievUnit').textContent,'秒');
await ctx.setIev();assert.equal(requests.at(-1).url,'/api/imgevery?sec=91');
state.ieve=300;await ctx.poll();
for(const [id,group,value] of [['city','city','杭州'],['pay','cd',23]]){
  el(id).value=value;el(id).dispatch('input');
  assert(!el(group+'Draft').hidden&&!el(group+'Reset').hidden);
  assert(el('navRotation').classList.contains('dirty'));
  el(group+'Reset').click();
  assert.equal(el(id).value,state[id]);
  assert(el(group+'Draft').hidden&&el(group+'Reset').hidden);
  assert(!el('navRotation').classList.contains('dirty'));
}
console.log('PASS: 本地主题切换、非整分时长、分组草稿提示和独立撤销');

// ---- 表单草稿与提交 ----
document.activeElement=el('cdn');el('cdn').value='新计划';
el('cdn').dispatch('input');
document.activeElement=null;
ctx.render(state);
assert.equal(el('cdn').value,'新计划','焦点移出后，轮询仍不能覆盖输入');
el('turn').value='360';el('turn').dispatch('input');
assert.equal(el('saveRotation').disabled,false);
await ctx.poll();assert.equal(el('turn').value,'360');
el('resetRotation').click();
assert.equal(+el('turn').value,180);
el('turn').value='240';el('turn').dispatch('input');
ctx.pickMove(0,1);ctx.pickToggle(5);
await ctx.poll();assert.equal(el('pageCount').textContent,'5 / 6');
el('saveRotation').click();await flush();
assert.equal(requests.at(-1).url,'/api/pages?mask=31&seq=1,0,2,3,4&turn=240');
await ctx.poll();
assert.equal(el('saveRotation').disabled,true);
assert.equal(el('cdn').value,'新计划');
assert.equal(ctx.asClock(86400),'24:00:00');
assert.equal(ctx.asClock(59.2),'01:00');
assert.equal(ctx.asClock(-.2),'00:00');
state.busy=true;state.stage=2;await ctx.poll();
assert.equal(el('shotmask').hidden,false);
assert.equal(el('nextPhoto').disabled,true);
assert.equal(el('countdown').textContent,'正在清屏');
state.stage=14;await ctx.poll();
assert.equal(el('countdown').textContent,'灰阶刷新 12 / 37');
state.busy=false;state.stage=0;await ctx.poll();
assert.equal(el('nextPhoto').disabled,false);
assert.equal(el('shotmask').hidden,true);
console.log('PASS: 失焦后保留草稿、停留时间单改、撤销、顺序和时长一次保存、真实刷新阶段');
document.activeElement=null;
el('city').value='杭州';el('city').dispatch('input');ctx.setCity(false);await flush();
assert.equal(requests.at(-1).url,'/api/city?name=%E6%9D%AD%E5%B7%9E&apply=0');
el('city').value='天津';el('city').dispatch('input');
state.pending=true;await ctx.poll();state.city='杭州';state.pending=false;await ctx.poll();
assert.equal(el('city').value,'天津','上一条命令成功后也要保留下一份草稿');
ctx.openInterval();
assert.equal(el('interval').open,true,'应打开停留时间对话框');
assert.equal(el('intervalTitle').textContent,'照片停留时间');
ctx.setIev();await flush();
assert.equal(requests.at(-1).url,'/api/imgevery?sec=300');
assert.equal(el('interval').open,false,'提交后对话框应关闭');
ctx.openInterval();el('iev').value='1440';el('iev').dispatch('input');
await ctx.setIev();
assert.equal(requests.at(-1).url,'/api/imgevery?sec=86400');
el('ssid').value=state.ssid;el('pw').value='a +#&?@=b';
const pendingWifi=ctx.wifi();
assert.equal(el('ask').open,true,'配网前应弹出确认');
el('askOK').click();
await pendingWifi;await flush();
const wifi=requests.at(-1);
assert.equal(wifi.url,'/api/wifi/connect');
assert.equal(wifi.opts.method,'POST');
assert.equal(wifi.opts.body.get('pass'),'a +#&?@=b');
assert.equal(wifi.opts.headers['X-Ink-Setup'],'1');
assert.equal(el('pw').value,'');
assert(el('wifiSave').disabled);
wifiReply={step:'checking'};
await ctx.wifiStatus(Date.now(),true);
assert.match(el('wifiResult').textContent,/正在试连/);
wifiReply={step:'failed'};
await ctx.wifiStatus(Date.now());
assert.match(el('wifiResult').textContent,/原配置已保留/);
assert(!el('wifiSave').disabled && !el('scan').disabled);
ctx.wifiBusy(true);
wifiReply={step:'storage'};
await ctx.wifiStatus(Date.now());
assert.match(el('wifiResult').textContent,/SD 卡/);
assert(!el('pw').disabled);
el('wifiDetails').open=true;
ctx.wifiBusy(true);
wifiReply={step:'connected',ip:'192.168.1.75'};
const scansBefore=requests.filter(r=>r.url==='/api/wifi/scan').length;
await ctx.wifiStatus(Date.now(),true);
assert(el('wifiResult').textContent.includes('http://192.168.1.75/'));
assert(!el('wifiDetails').open && !el('wifiSave').disabled);
assert.equal(requests.filter(r=>r.url==='/api/wifi/scan').length,scansBefore);
ctx.wifiBusy(true);
wifiReply={step:'connected',ip:'0.0.0.0'};
await ctx.wifiStatus(Date.now()-46000);
assert(!el('wifiResult').textContent.includes('0.0.0.0'));
assert(!el('wifiSave').disabled);
ctx.wifiBusy(true);
wifiReply={step:'idle'};
await ctx.wifiStatus(Date.now(),true);await flush();
assert.equal(requests.at(-1).url,'/api/wifi/scan');
assert(!el('scan').disabled);
ctx.renderDevice({...state,firmware:'0123456789abcdef0123456789abcdef'});
assert(el('cards').children.some(row=>row.lastElementChild.textContent==='0123456789ab'));
console.log('PASS: 配网状态恢复、失败解锁、重新扫描、已连接地址和固件标识');
failNext=true;
assert.equal(await ctx.act('/api/fix?name=0','ok'),false);
assert.match(el('msg').textContent,/设备正忙/);
console.log('PASS: 表单草稿、城市/停留时间提交、配网 POST、错误提示');

// ---- 图库 ----
ctx.location&&(ctx.location.hash='#gallery');
await ctx.route();await flush();
await ctx.imgLs();await flush();
assert.equal(el('iwall').children.length,83,'图库应铺 83 张');
assert.equal(thumbsOf(),83,'每张缩略图各取一次');
const second=el('iwall').children[1];
second.click();
assert.equal(el('ivn').textContent,items[1].n);
assert.equal(el('imgv').open,true);
const largeTimer=()=>[...timers].reverse().find(t=>t.ms===220&&!t.cancelled);
const largeCount=()=>requests.filter(r=>r.url.includes('&large=1')).length;
const beforeLarge=largeCount();
failNext=true;await largeTimer().fn();
assert.equal(largeCount(),beforeLarge+1);
const delayedLarge=[...timers].reverse().find(t=>t.ms===900&&!t.cancelled);
assert(delayedLarge);
await delayedLarge.fn();await flush();
assert.equal(largeCount(),beforeLarge+2,'预览读卡失败应重试一次');
assert.equal(el('ivi').src,'blob:x');
ctx.ivOpen(items[3].n);
const abandoned=largeTimer();
el('imgv').close();
await abandoned.fn();
assert.equal(largeCount(),beforeLarge+2,'关掉预览不能继续取大图');
const before=thumbsOf();
state.cur=items[2].n;state.fix=items[1].n;
await ctx.poll();await flush();await flush();
assert.equal(el('iwall').children[2].classList.contains('cur'),true);
assert.equal(el('iwall').children[1].classList.contains('fx'),true);
assert.equal(thumbsOf(),before,'只换标记时不该重下缩略图');
assert(requests.some(r=>r.url==='/api/img?start=80'),'应翻到第二页');
console.log('PASS: 分页图库 83 张、带引号文件名、标记更新不重载缩略图');

// ---- 卡忙 202 重试 ----
galleryBusy=true;
await ctx.imgLs();
assert.match(el('ist').textContent,/自动重试/);
assert.equal(el('iwall').children.length,83);
galleryBusy=false;
const lastRetry=()=>[...timers].reverse().find(t=>t.ms===3000&&!t.cancelled);
const retry=lastRetry();
assert(retry);retry.fn();await flush();await flush();
assert.match(el('ist').textContent,/83 张照片/);
failNext=true;await ctx.imgLs();
assert.match(el('ist').textContent,/设备正忙.*自动重试/);
assert.equal(el('iwall').children.length,83);
lastRetry().fn();await flush();await flush();
assert.match(el('ist').textContent,/83 张照片/);
assert.equal(el('iwall').children.length,83);
galleryBusy=true;
await ctx.imgLs();
const stale=lastRetry();
await ctx.imgLs();
const count=requests.length;
stale.fn();await flush();assert.equal(requests.length,count);
for(let attempt=1;attempt<=6;attempt++){
  const t=lastRetry();
  assert(t&&!t.done);t.done=true;t.fn();await flush();await flush();
}
assert.match(el('ist').textContent,/稍后刷新/);
galleryBusy=false;
await ctx.imgLs();
el('search').value='风景';ctx.displayGallery();
assert.equal(el('iwall').childElementCount,1);
el('search').value='no_match';ctx.displayGallery();el('emptyAction').click();
assert.equal(el('search').value,'');assert.equal(el('iwall').childElementCount,83);
ctx.setFilter('fix');assert.equal(el('iwall').childElementCount,1);
ctx.setFilter('cur');assert.equal(el('iwall').childElementCount,1);
ctx.setFilter('all');
const cachedImage=el('iwall').children[1].querySelector('img');
el('search').value='风景';ctx.displayGallery();
assert(!el('clearFilter').hidden);
el('clearFilter').click();
assert.equal(el('search').value,'');
assert.equal(el('iwall').children[1].querySelector('img'),cachedImage,'筛选复用缩略图');
assert(el('clearFilter').hidden);
console.log('PASS: 搜索、当前和固定筛选、卡忙 202 / 503、延迟重试、取消旧请求及重试上限');

const firstTile=el('iwall').firstChild;
for(galleryFault of ['busy','duplicate','changed','truncated','loop','size','version']){
  await ctx.imgLs();
  assert(el('iwall').firstChild===firstTile,'遇到 '+galleryFault+' 应保留完整列表');
  assert.equal(el('iwall').childElementCount,83);
  assert.match(el('ist').textContent,/自动重试/);
}
galleryFault='';
lastRetry().fn();await flush();await flush();
assert.match(el('ist').textContent,/83 张照片/);
assert(el('iwall').firstChild===firstTile,'恢复后相同列表应保留原来的缩略图');
const freshStart=requests.length;
await ctx.imgLs(0,true);await flush();
assert.deepEqual(requests.slice(freshStart).filter(r=>r.url.startsWith('/api/img?')).map(r=>r.url),
  ['/api/img?start=0&refresh=1','/api/img?start=40','/api/img?start=80']);
state.gver++;
const beforeSync=requests.length;
await ctx.poll();await flush();await flush();
assert.equal(requests.slice(beforeSync).filter(r=>r.url.startsWith('/api/img?')).length,3);
console.log('PASS: 手动刷新只重扫一次、其他客户端更新、跨页版本保护、大图重试及取消');
ctx.location.hash='#home';ctx.route();await flush();
const beforeBoot=shotCount();
state.up=12;state.rev=0;state.busy=true;state.stage=1;state.page=0;state.cur='';
await ctx.poll();await flush();
assert.equal(shotCount(),beforeBoot);
assert.equal(el('current').textContent,'正在准备首屏');
assert.equal(el('shot').hidden,true);
state.up=55;state.rev=1;state.busy=false;state.stage=0;state.page=7;state.cur=items[0].n;
await ctx.poll();await flush();await flush();
assert.equal(shotCount(),beforeBoot+1);
assert.equal(el('shot').hidden,false);
assert.equal(el('quickCount').textContent,'83');
assert.equal(el('quickIndex').textContent,'1 / 14');
ctx.ivOpen(items[5].n);ctx.ivStep(1);
assert.equal(el('ivn').textContent,items[6].n,'大图翻页能跨快捷分组');
assert.equal(el('ivIndex').textContent,'7 / 83');
assert.equal(el('quickIndex').textContent,'2 / 14');
el('photoView').dispatch('touchstart',{touches:[{clientX:80,clientY:50}]});
el('photoView').dispatch('touchend',{touches:[],changedTouches:[{clientX:180,clientY:55}]});
assert.equal(el('ivn').textContent,items[5].n,'向右滑动返回上一张');
el('photoView').dispatch('touchstart',{touches:[{clientX:80,clientY:50}]});
el('photoView').dispatch('touchend',{touches:[],changedTouches:[{clientX:135,clientY:150}]});
assert.equal(el('ivn').textContent,items[5].n,'上下滚动不翻图');
failNext=true;await ctx.ivPush();
assert(el('imgv').open,'上屏失败时保留正在看的照片');
el('imgv').close();
console.log('PASS: 跨页中断、变更、重复与大小不一致时保留列表，重启后等待真实画面');

// ---- 离线、重复操作和删除确认，仅发给本文件内的假设备 ----
failNext=true;await ctx.poll();
assert.equal(el('online').textContent,'连接不稳');
failNext=true;await ctx.poll();
assert.equal(el('online').textContent,'离线');
assert.equal(el('nextPhoto').disabled,true);
assert.equal(el('countdown').textContent,'--:--');
const offlineCount=requests.length;
el('nextPhoto').click();await flush();
assert.equal(requests.length,offlineCount);
await ctx.poll();await flush();
assert.equal(el('online').textContent,'设备在线');
assert.equal(el('city').value,'天津','重连应保留草稿');
const nextCount=()=>requests.filter(r=>r.url==='/api/cast?mode=frame&next=1').length;
const beforeNext=nextCount();
el('nextPhoto').click();el('nextPhoto').click();await flush();
assert.equal(nextCount(),beforeNext+1,'连续点击不能重复发送换图命令');
await ctx.poll();assert.equal(el('nextPhoto').disabled,true);
state.busy=true;state.stage=3;await ctx.poll();
assert.equal(el('countdown').textContent,'灰阶刷新 1 / 37');
state.busy=false;state.stage=0;state.rev++;state.cur=items[2].n;
await ctx.poll();await flush();await flush();
assert.equal(el('nextPhoto').disabled,false);
ctx.location.hash='#gallery';ctx.route();await flush();await flush();
const removed=items[1].n;
ctx.ivOpen(removed);
const cancelled=ctx.deletePhoto();
assert.equal(el('ask').open,true);
assert(el('askText').textContent.includes(removed));
assert.match(el('askText').textContent,/取消固定/);
el('ask').close();await cancelled;
assert.equal(items.length,83);assert.equal(el('imgv').open,true);
assert(!requests.some(r=>r.url.startsWith('/api/del?')));
const confirmed=ctx.deletePhoto();el('askOK').click();await confirmed;await flush();await flush();
assert.equal(items.length,82);
assert.equal(el('imgv').open,false);
assert.equal(el('iwall').children.length,82);
assert(!items.some(x=>x.n===removed));
assert.equal(state.fix,'');
console.log('PASS: 断线重连、屏蔽重复换图、取消和确认删除、固定项清理');

// ---- 上传：BMP 打包与灰度口径 ----
const gray=Uint8Array.from({length:384000},(_,i)=>i%256);
const packed=Buffer.from(ctx.iBmp(gray));
assert.equal(packed.length,385078);
assert.equal(packed.readUInt32LE(2),385078);
assert.equal(packed.readUInt32LE(10),1078);
assert.equal(packed.readUInt16LE(28),8);
for(let y=0;y<480;y++)
  assert.deepEqual(packed.subarray(1078+y*800,1078+(y+1)*800),Buffer.from(gray.subarray((479-y)*800,(480-y)*800)));
const rowLut=ctx.buildRowLut(calibration);
assert.equal(rowLut.length,480*256);
const expectedGray=readFileSync(new URL('../.test/preview.bin',import.meta.url));
assert(Buffer.from(rowLut).equals(expectedGray),'上传预览必须逐行匹配固件');
const rgba=new Uint8Array(384000*4);
ctx.applyGray(gray,rgba);
for(let i=0;i<384000;i++)assert.equal(rgba[i*4],expectedGray[Math.floor(i/800)*256+gray[i]]);
assert.equal(ctx.buildRowLut({ref:refs}),null);
const lut=ctx.iLut();
assert.equal(lut[0],Math.round(refs[0]*255));
assert.equal(lut[255],Math.round(refs.at(-1)*255));
assert(lut.every((v,i)=>i===0||v>=lut[i-1]),'灰度映射必须单调');
const taken=new Set(['01_img.bmp','01_img_2.bmp']);
assert.equal(ctx.freeName('01_img',taken),'01_img_3.bmp');
const job={name:'风景.png',g:gray};
await ctx.putItem(job,0,taken);
const sent=requests.at(-1);
assert.equal(sent.url,'/api/put');assert.equal(sent.opts.headers['X-Create-Only'],'1');
assert.equal(sent.opts.headers['X-Name'],'01_img_3.bmp');
assert.equal(sent.opts.body.size,385078);
assert.equal(job.ok,1);
conflict=true;
const other={name:'风景.png',g:gray};
await ctx.putItem(other,0,taken);
assert.equal(other.target,'01_img_5.bmp');
assert.deepEqual(requests.slice(-2).map(r=>r.opts.headers['X-Name']),['01_img_4.bmp','01_img_5.bmp']);
assert(requests.slice(-2).every(r=>r.opts.headers['X-Create-Only']==='1'));
console.log('PASS: 浏览器 BMP 尺寸/行序、逐行校准、86 级灰阶预览与 C++ 完全一致');

// ---- 照片编辑：比较未经设备映射的 BMP 像素和已映射的预览 ----
{
const neutral={brightness:0,contrast:0,shadows:0,highlights:0,sharpness:0};
const src={g:gray,left:0,right:800,top:0,bottom:480};
const tune=(params,image=src)=>ctx.tuneGray(image,{...neutral,...params});
assert.equal(tune({}),gray);
assert.equal(tune({brightness:100})[190],255);
assert.equal(tune({brightness:-100})[20],0);
const contrast=tune({contrast:50});
assert(contrast[78]<78&&contrast[155]>155);
const shadow=tune({shadows:100}),light=tune({highlights:-100});
assert(shadow[64]>64&&shadow[192]===192);
assert(light[192]<192&&light[64]===64);
for(const sign of [-1,1]) {
  const ramp=tune({shadows:100*sign,highlights:-100*sign});
  assert.equal(ramp[0],0);assert.equal(ramp[255],255);
  for(let i=1;i<256;i++)assert(ramp[i]>=ramp[i-1]);
}
const flat={...src,g:new Uint8Array(384000).fill(100)};
assert.deepEqual(Buffer.from(tune({sharpness:100},flat)),Buffer.from(flat.g));
flat.g[805]=195;flat.g[1599]=0;
const sharp=tune({sharpness:100},flat);
assert.equal(sharp[805],255);assert(sharp[804]<100);
assert.equal(sharp[1600],100,'锐化不可跨行');
assert.equal(flat.g[805],195,'保留未调节的原始像素');
flat.g.fill(255);
const matte=tune({brightness:-80,sharpness:100},{...flat,left:200,right:600,top:20,bottom:460});
assert.equal(matte[20*800+199],255);assert.equal(matte[20*800+200],175);
assert.equal(matte[19*800+400],255);assert.equal(matte[460*800+400],255);

let frame,preview,reads=0,closed=0;
ctx.requestAnimationFrame=fn=>{assert(!frame);frame=fn;return 1};
ctx.cancelAnimationFrame=()=>{frame=null};
function paint(){const draw=frame;frame=null;draw()}
ctx.createImageBitmap=async()=>({width:800,height:480,close(){closed++}});
const canvasContext=Node.prototype.getContext;
Node.prototype.getContext=function(){
  const context=canvasContext.call(this);
  context.getImageData=()=>{
    reads++;
    const data=new Uint8ClampedArray(384000*4);
    for(let i=0;i<data.length;i+=4){
      data[i]=200;data[i+1]=100;data[i+2]=10;data[i+3]=255;
    }
    return {data};
  };
  if(this.id==='cvc')context.putImageData=im=>{preview=im.data};
  return context;
};
ctx.openUpload();
ctx.addFiles([{name:'first.jpg'},{name:'second.jpg'}],0.5);
await vm.runInContext('decodeQueue',ctx);
const [first,second]=vm.runInContext('IMGS',ctx);
assert(el('uploadAndShow').hidden,'多选时不提供单张上屏');
el('hideUpload').click();
assert(!el('resumeQueue').hidden&&el('queueSummary').textContent.includes('2 张'));
el('resumeQueue').click();
assert(!el('uploadBox').hidden&&el('resumeQueue').hidden);
assert.equal(el('uploadLabel').textContent,'添加照片');
let pickerOpens=0;
el('ifile').addEventListener('click',()=>pickerOpens++);
document.querySelectorAll('[data-upload]').at(-1).click();
assert.equal(pickerOpens,1,'队列展开后应允许直接继续选图');
const baseGray=120; // (200*30 + 100*59 + 10*11) / 100 向下取整
assert(first.g.every(v=>v===baseGray)&&second.g.every(v=>v===baseGray));
await ctx.iEdit(0);paint();
const view=mode=>document.querySelectorAll('[data-view]').find(b=>b.dataset.view===mode);
const slide=(id,value)=>{el(id).value=String(value);el(id).dispatch('input')};
assert.equal(preview[0],expectedGray[baseGray]);
view('color').click();paint();assert.deepEqual([...preview.slice(0,3)],[200,100,10]);
slide('brightness',22);slide('contrast',0);paint();
assert.equal(el('brightnessVal').textContent,'+22');
assert.equal(view('after').getAttribute('aria-pressed'),'true');
assert.equal(preview[0],expectedGray[142]);
view('before').click();paint();assert.equal(preview[0],expectedGray[baseGray]);
assert.equal(reads,3,'滑动和切换对比不应重复采样原图');
el('more').click();el('resetTone').click();paint();
assert.equal(el('czoomv').textContent,'1.20×');
assert.equal(preview[0],expectedGray[baseGray]);
slide('brightness',55);el('crop').close();
assert.equal(frame,null);assert.equal(first.ck,1);assert.equal(first.g[0],baseGray);
await ctx.iEdit(0);paint();
slide('brightness',22);el('resetCrop').click();
el('cropOK').click(); // 在下一帧到来前立即应用
assert.equal(first.g[0],142);assert.equal(second.g[0],baseGray);
await ctx.iEdit(0);paint();
assert.equal(el('brightnessVal').textContent,'+22');
assert.equal(preview[0],expectedGray[142]);
el('cropOK').click();assert.equal(first.g[0],142,'再次应用不可叠加');
await ctx.iEdit(0);paint();el('resetTone').click();el('crop').close();
assert.equal(first.tone.brightness,22);assert.equal(second.tone.brightness,0);
assert.equal(closed,6);
await ctx.putItem(first,0,new Set());
const result=new Uint8Array(await requests.at(-1).opts.body.arrayBuffer());
assert(result.subarray(1078).every(v=>v===142),'BMP 使用已调整、未经过屏幕校准的灰度');
console.log('PASS: 五项图像调节、边界和留白、原图对比、取消与应用、队列隔离、实际上传像素');

// 卡上照片的编辑不能改变同一会话里尚未上传的草稿。
const stored="湖边 + 20% #1.BMP";
assert.equal(ctx.copyStem('02_北方的湖.bmp'),'02_edit');
assert.equal(ctx.copyStem('___山水.bmp'),'img_edit');
const posts=()=>requests.filter(r=>r.url==='/api/photo');
ctx.ivOpen(stored);
const obsolete=ctx.editStoredPhoto();
ctx.ivOpen('other.bmp');await obsolete;
assert(!el('crop').open,'翻页后不能打开上一张的编辑器');
ctx.ivOpen(stored);missingTag=true;
await ctx.editStoredPhoto();missingTag=false;
assert(!el('crop').open,'不接受缺少版本的响应');
failNext=true;await ctx.editStoredPhoto();
assert(!el('crop').open&&!el('ivedit').disabled);
el('ivedit').click();await flush();await flush();
assert(el('crop').open&&!el('cropCopy').hidden);paint();
assert(requests.some(r=>r.url==='/api/photo?name='+encodeURIComponent(stored)));
assert.equal(el('cropname').textContent,stored);
assert.equal(el('brightnessVal').textContent,'0');
await ctx.cok();assert(!el('ask').open,'没有改动时不覆盖原图');
slide('brightness',13);
const abandoned=ctx.cok();assert(el('ask').open);
el('ask').close();await abandoned;
assert.equal(posts().length,0);assert(el('crop').open);
for(const status of [412,404,503]){
  photoStatus=status;
  const denied=ctx.cok();el('askOK').click();await denied;
  assert(el('crop').open&&!el('cropCopy').disabled&&!el('editFields').inert);
  assert.equal(el('brightnessVal').textContent,'+13','保存失败保留草稿');
}
assert.equal(posts().length,3);
photoStatus=200;
const save=ctx.cok();el('askOK').click();await save;
assert.equal(posts().length,4);
const updated=posts().at(-1).opts;
assert.equal(updated.method,'POST');
assert.equal(updated.headers['If-Match'],savedTag);
assert.equal(updated.headers['X-Name'],encodeURIComponent(stored));
assert(new Uint8Array(await updated.body.arrayBuffer()).subarray(1078).every(v=>v===133));
assert(!el('crop').open&&el('imgv').open);
assert.equal(el('ivn').textContent,stored);
await ctx.editStoredPhoto();paint();
slide('brightness',-5);conflict=true;
const copying=ctx.saveStoredPhoto(true);
assert(el('editFields').inert&&el('cropOK').disabled);
await ctx.saveStoredPhoto(true);await copying;
const copies=requests.filter(r=>r.url==='/api/put').slice(-2);
assert(copies.every(r=>r.opts.headers['X-Create-Only']==='1'));
assert.equal(copies[1].opts.headers['X-Name'],'201_edit_2.bmp');
assert.equal(el('ivn').textContent,'201_edit_2.bmp');
assert.equal(posts().length,4);assert.equal(el('recent').hidden,false);
el('imgv').close();
assert(first.g.every(v=>v===142)&&second.g.every(v=>v===baseGray));
await ctx.iEdit(0);paint();
assert(el('cropCopy').hidden);assert.equal(el('cropOK').textContent,'应用调整');
el('crop').close();
Node.prototype.getContext=canvasContext;
console.log('PASS: 卡上原图读取、过期响应、覆盖确认、版本冲突、另存副本、队列隔离');
}
// 无须硬件，验证只在明确选择、成功写入且未离开时才上屏。
const casts=()=>requests.filter(r=>r.url.startsWith('/api/page?n=8&img='));
ctx.iDrop(1);assert(!el('uploadAndShow').hidden&&!el('uploadAndShow').disabled);
const nCasts=casts().length;
conflict=true;
await ctx.uploadAll(true);await flush();
assert.equal(casts().length,nCasts+1);
assert.equal(casts().at(-1).url,'/api/page?n=8&img=01_first_2.bmp');
state.rev++;await ctx.poll();await flush();
ctx.location.hash='#gallery';ctx.route();await flush();
ctx.openUpload();
ctx.addFiles([{name:'plain.jpg'}],0.5);
await vm.runInContext('decodeQueue',ctx);
await ctx.uploadAll();await flush();
assert.equal(casts().length,nCasts+1,'普通上传不应改变画面');
assert.equal(el('uploadLabel').textContent,'上传照片');
console.log('PASS: 找回上传队列、仅单张可上屏、冲突改名后按实际文件名点播');

// 轮播的组合命令必须等板端状态确认，失败、撤销或离开页面均不切换。
ctx.location.hash='#rotation';ctx.route();await flush();
const starts=()=>requests.filter(r=>r.url==='/api/cast?mode=info').length;
const begin=async t=>{
  el('turn').value=String(t);el('turn').dispatch('input');
  assert.equal(el('startLabel').textContent,'保存并开始');
  const changing=ctx.setMode(0);
  assert(el('ask').open);el('askOK').click();
  await changing;await flush();assert.equal(starts(),0);
};
await begin(210);state.save=-1;await ctx.poll();assert.equal(starts(),0);
assert(!el('orderDraft').hidden);
state.save=1;await begin(220);ctx.location.hash='#device';ctx.route();await ctx.poll();
assert.equal(starts(),0);ctx.location.hash='#rotation';ctx.route();await flush();
await begin(225);
failNext=true;await ctx.poll();failNext=true;await ctx.poll();
await ctx.poll();await flush();
assert.equal(starts(),0,'断线恢复后不应自动切换模式');
await begin(230);state.pending=true;await ctx.poll();assert.equal(starts(),0);
state.pending=false;await ctx.poll();await flush();
assert.equal(starts(),1);await ctx.poll();assert.equal(starts(),1);
console.log('PASS: 开始轮播须等保存确认，写卡失败、离页、断线、待处理状态均不抢先切换');
console.log('ALL PASS: 控制台交互测试');



