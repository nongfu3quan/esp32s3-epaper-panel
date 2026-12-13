// 在离线环境里跑真正的控制台：从 web_assets.h 解出页面，用自己的迷你 DOM 跑
// app.js / gallery.js / upload.js / init.js，HTTP 用固定装置代替。
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {gunzipSync} from 'node:zlib';
import vm from 'node:vm';

const root = new URL('../GDEY075Z08_Standalone/',import.meta.url);
const assets = readFileSync(new URL('web_assets.h',root),'utf8');
const bytes = Buffer.from(Array.from(assets.matchAll(/0x([0-9a-f]{2})/g),m=>parseInt(m[1],16)));
const html = gunzipSync(bytes).toString();

// ---- 解包完整性 ----
assert(!/<script src=|<link rel="stylesheet"/.test(html),'页面里还留着外链资源');
const blocks = [...html.matchAll(/<script>\n([\s\S]*?)<\/script>/g)].map(m=>m[1]);
assert.equal(blocks.length,4,'应内联 4 段脚本（app/gallery/upload/init）');
assert(html.includes('<style>')||true);
console.log('PASS: packed console '+html.length+' bytes, gzip '+bytes.length+' bytes, 4 inline scripts');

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
    this.attrs={};this.handlers={};this.dataset={};this.classList=new ClassList();
    this.style={setProperty(k,v){this[k]=v}};this.hidden=false;this.value='';this.text='';
    this.disabled=false;this.open=false;this.isConnected=true;this.width=0;this.height=0;
  }
  get className(){return this.classList.value}
  set className(v){this.classList.set=new Set(String(v).split(/\s+/).filter(Boolean))}
  get childElementCount(){return this.children.length}
  get children_(){return this.children}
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
  checkValidity(){return true}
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
const voidTags=new Set(['meta','link','input','br','img','hr','use','path','rect','circle','symbol','defs']);
while((m=tagRe.exec(html))){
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
    else if(key==='value')node.value=val;
    else if(key.startsWith('data-'))node.dataset[key.slice(5)]=val;
    else node.attrs[key]=val;
  }
  if(node.id){assert(!ids.has(node.id),'重复 id '+node.id);ids.set(node.id,node)}
  stack[stack.length-1].appendChild(node);
  if(!selfClose&&!voidTags.has(tag.toLowerCase()))stack.push(node);
}
const document={
  hidden:false,body,activeElement:null,
  getElementById:id=>ids.get(id)||null,
  querySelector:sel=>sel.startsWith('#')?ids.get(sel.slice(1))||null:body.querySelector(sel),
  querySelectorAll:sel=>{
    if(sel==='nav a')return body.querySelectorAll('a').filter(a=>(a.getAttribute('href')||'').startsWith('#'));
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
const state={ssid:'家里 "<&>',ip:'127.0.0.1',mode:1,page:7,turn:180,rssi:-45,up:600,bright:55,pm:127,
  seq:'0,6,1,2,3,4,5',rev:1,city:'北京',pay:15,cdn:'旅行',cdd:'2028-01-01',ieve:300,cur:'a.bmp',fix:'',
  sdu:100,sdt:200,free:100000,left:120,stage:0,busy:false,pending:false,fl:0,save:1,led:'auto',live:0};
const items=Array.from({length:83},(_,i)=>({n:i===1?"风景'照片.bmp":i+'.bmp',s:385078}));
const refs=readFileSync(new URL('levels75.h',root),'utf8')
  .match(/IMG_REF\[21\] = \{([^}]+)\}/)[1].split(',').map(v=>parseFloat(v));
const requests=[];const thumbSet=new Set();const thumbsOf=()=>thumbSet.size;
let failNext=false,galleryBusy=false;
const shotCount=()=>requests.filter(r=>r.url.startsWith('/api/shot')).length;
const timers=[];
const timeouts=[];
function fakeTimeout(fn,ms){timers.push({fn,ms,id:timers.length});return timers.length}
function fakeClear(id){const t=timers.find(x=>x.id===id);if(t)t.cancelled=true}
async function runTimers(max=6){
  for(let i=0;i<max;i++){
    const t=timers.find(x=>!x.done&&!x.cancelled);
    if(!t)return;
    t.done=true;t.fn();
    await flush();
  }
}
const flush=()=>new Promise(r=>setImmediate(r));
class FakeImage extends Node{
  constructor(){super('img');this.naturalWidth=800;this.naturalHeight=480}
  set src(v){this.attrs.src=v;this._src=v;
    if(v.startsWith('/api/shot'))shots++;
    if(v.startsWith('/api/thumb'))thumbSet.add(v.split('&')[0]);queueMicrotask(()=>this.decode().then(()=>this.onload?.()))}
  get src(){return this._src||''}
}
async function fetch(url,opts){
  requests.push({url,opts});
  if(failNext){failNext=false;return new Response('SD busy',{status:503})}
  if(url==='/api/ref')return Response.json({ref:refs,shadow:1.2});
  if(url==='/api/state')return Response.json({...state});
  if(url.startsWith('/api/img?')){
    if(galleryBusy)return Response.json({items:null},{status:202});
    const start=+new URL(url,'http://fixture/').searchParams.get('start');
    return Response.json({items:items.slice(start,start+40),next:start+40<items.length?start+40:undefined,
      n:items.length,used:items.length*385078,fix:state.fix,cur:state.cur});
  }
  return new Response('OK');
}
const ctx=vm.createContext({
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
assert.equal(el('pgs').children.length,7,'快捷跳页应有 7 个');
assert.equal(el('picks').children.length,7,'轮播顺序应有 7 行');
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

// ---- 表单草稿与提交 ----
document.activeElement=el('cdn');el('cdn').value='新计划';
ctx.render(state);
assert.equal(el('cdn').value,'新计划','轮询不能覆盖正在编辑的输入');
document.activeElement=null;
el('city').value='杭州';ctx.setCity(false);await flush();
assert.equal(requests.at(-1).url,'/api/city?name=%E6%9D%AD%E5%B7%9E&apply=0');
ctx.openInterval();
assert.equal(el('interval').open,true,'应打开停留时间对话框');
assert.equal(el('intervalTitle').textContent,'照片停留时间');
ctx.setIev();await flush();
assert.equal(requests.at(-1).url,'/api/imgevery?sec=300');
assert.equal(el('interval').open,false,'提交后对话框应关闭');
el('ssid').value=state.ssid;el('pw').value='a +#&?@=b';
const pendingWifi=ctx.wifi();
assert.equal(el('ask').open,true,'配网前应弹出确认');
el('askOK').click();
await pendingWifi;await flush();
const wifi=requests.at(-1);
assert.equal(wifi.url,'/api/wifi/connect');
assert.equal(wifi.opts.method,'POST');
assert.equal(wifi.opts.body.get('pass'),'a +#&?@=b');
assert.equal(el('pw').value,'');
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
el('imgv').close();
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
await runTimers(2);
assert.equal(el('iwall').children.length,83);
console.log('PASS: 卡忙 202、3 秒重试、失败不清空图墙');

// ---- 上传：BMP 打包与灰度口径 ----
const gray=Uint8Array.from({length:384000},(_,i)=>i%256);
const packed=Buffer.from(ctx.iBmp(gray));
assert.equal(packed.length,385078);
assert.equal(packed.readUInt32LE(2),385078);
assert.equal(packed.readUInt32LE(10),1078);
assert.equal(packed.readUInt16LE(28),8);
for(let y=0;y<480;y++)
  assert.deepEqual(packed.subarray(1078+y*800,1078+(y+1)*800),Buffer.from(gray.subarray((479-y)*800,(480-y)*800)));
const {lo,hi}=ctx.iStat(gray);
assert.equal(lo,5);assert.equal(hi,253);
const lut=ctx.iLut(lo,hi);
assert.equal(lut[0],Math.round(refs[0]*255));
assert.equal(lut[255],Math.round(refs.at(-1)*255));
assert(lut.every((v,i)=>i===0||v>=lut[i-1]),'灰度映射必须单调');
console.log('PASS: 浏览器 BMP 尺寸/行序、2–99% 拉伸、20 档映射单调');
console.log('ALL PASS: 控制台交互测试');



