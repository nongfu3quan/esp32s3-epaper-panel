'use strict';
// The scripts share this document. Only the ESP32 is authoritative for
// playback, completion, and persisted settings.
const $ = id => document.getElementById(id);
const all = selector => Array.from(document.querySelectorAll(selector));
const on = (id,event,fn) => $(id).addEventListener(event,fn);
const click = (id,fn) => on(id,'click',fn);
const show = (id,yes) => { $(id).hidden = !yes; };
const text = (id,value) => {
  if ($(id).textContent !== String(value)) $(id).textContent=value;
};
const pressed = (button,yes) => button.setAttribute('aria-pressed',String(!!yes));
const encode = encodeURIComponent;
const pad = n => String(n).padStart(2,'0');
const bytes = n => new TextEncoder().encode(n).length;
const PAGES = ['天气','日历·黄历','行情','倒计时','金句','热点'];
const ALL_PAGES=(1<<PAGES.length)-1;
const MODES = ['信息轮播','电子相框'];
const ui = {
  state:null, tab:'home', synced:0, requested:0, offline:true, failures:0, polling:false,
  generation:0, action:null, lastShot:-1, shotBusy:false, saving:{}, dirty:{}
};

function element(tag,cls,value) {
  const e=document.createElement(tag);
  if(cls) e.className=cls;
  if(value!=null) e.textContent=value;
  return e;
}
function button(label,cls,fn) {
  const b=element('button',cls,label);
  b.type='button';
  b.addEventListener('click',fn);
  return b;
}
function arrow(label,direction,fn) {
  const b=button('','icon',fn);
  b.title=label;
  b.setAttribute('aria-label',label);
  b.innerHTML='<svg class="'+direction+'"><use href="#next"/></svg>';
  return b;
}
function size(n) {
  if(!Number.isFinite(n)) return '—';
  const index=Math.max(0,Math.min(3,Math.floor(Math.log2(n||1)/10)));
  return +(n/1024**index).toFixed(index===0?0:1)+' '+['B','KB','MB','GB'][index];
}
function duration(n) {
  if(n>=3600 && n%3600===0) return n/3600+' 小时';
  if(n>=60 && n%60===0) return n/60+' 分钟';
  return n+' 秒';
}
function uptime(t) {
  const d=Math.floor(t/86400),h=Math.floor(t%86400/3600),m=Math.floor(t%3600/60);
  return d?d+' 天 '+h+' 小时':h?h+' 小时 '+m+' 分':m?m+' 分 '+t%60+' 秒':t+' 秒';
}
function asClock(sec) {
  const n=Math.max(0,Math.ceil(sec));
  return (n>=3600?pad(Math.floor(n/3600))+':':'')+pad(Math.floor(n/60)%60)+':'+pad(n%60);
}
let toastTimer;
function toast(message) {
  const msg=$('msg');
  // Native dialogs live in the top layer. Move feedback into the active one.
  const dialogs=all('dialog[open]');
  const parent=dialogs[dialogs.length-1]||document.body;
  if(msg.parentNode!==parent) parent.appendChild(msg);
  text('msg',message);
  msg.classList.add('on');
  clearTimeout(toastTimer);
  toastTimer=setTimeout(()=>msg.classList.remove('on'),3400);
}
function ask(title,message,ok,destructive=false) {
  if($('ask').open) return Promise.resolve(false);
  text('askTitle',title);text('askText',message);text('askOK',ok);
  $('askOK').className=destructive?'btn destructive':'btn primary';
  const d=$('ask');
  d.returnValue='';
  return new Promise(resolve=>{
    d.addEventListener('close',()=>resolve(d.returnValue==='yes'),{once:true});
    d.showModal();
  });
}
function valid(id) {
  const el=$(id);
  if(el.checkValidity()) return true;
  el.reportValidity();return false;
}
function progress(id,n,waiting=false) {
  const meter=$(id);
  meter.classList.toggle('indeterminate',waiting);
  meter.firstElementChild.style.width=Math.max(0,Math.min(100,n*100))+'%';
}

async function request(url,options={},timeout=12000) {
  const ctrl=new AbortController();
  const timer=setTimeout(()=>ctrl.abort(),timeout);
  try {
    const response=await fetch(url,{cache:'no-store',...options,signal:ctrl.signal});
    if(!response.ok) {
      const detail=await response.text();
      const known={409:'已存在同名照片',413:'照片太大',503:'设备正忙，请稍后重试',507:'内存不足或 SD 卡写入失败'};
      const message=url.startsWith('/api/files')?detail:known[response.status]||detail;
      const err=new Error(message||'设备返回 '+response.status);
      err.status=response.status;
      throw err;
    }
    if(options.photo)return {file:await response.blob(),tag:response.headers.get('ETag')};
    if(options.binary) return await response.blob();
    return options.message ? await response.text() : await response.json();
  } catch(e) {
    if(e.name==='AbortError') throw new Error('设备响应超时，请检查连接');
    if(e instanceof TypeError) throw new Error('网络连接中断，请稍后重试');
    throw e;
  } finally {clearTimeout(timer)}
}
function changed() {
  // A poll which started before a write must not roll back the new UI.
  ui.generation++;
  setTimeout(poll,450);
}
async function act(url,notice,options={}) {
  if(ui.offline){toast('请等待设备重新连接');return false}
  try {
    const message=await request(url,{...options,message:true});
    changed();
    if(notice!==false) toast(notice||message);
    return true;
  } catch(e) {toast(e.message);return false}
}
function inProgress(s=ui.state) {
  return !!(ui.action||s?.pending||s?.busy||s?.fl);
}
function canStart() {
  if(ui.offline||!ui.state){toast('请等待设备连接');return false}
  if(inProgress()||iBusy){toast('设备正在处理上一项操作');return false}
  return true;
}
function stageLabel(s) {
  if(s.stage>=3) return '灰阶刷新 '+(s.stage-2)+' / '+(s.nlv||37);
  if(s.stage===2||s.fl) return '正在清屏';
  if(s.stage===1) return '正在读取照片';
  if(s.busy) return '正在刷新屏幕';
  if(s.pending) return '设备正在处理请求';
  return ui.action?.title||'';
}
function drawTimer() {
  const s=ui.state;
  if(!s) return;
  const photo=s.page===7;
  const total=s.mode?s.ieve:photo?15:s.turn;
  const waiting=inProgress(s),active=waiting&&!ui.offline;
  const label=stageLabel(s);
  const left=Math.max(0,(s.left??0)-(Date.now()-ui.synced)/1000);
  const noTimer=ui.offline||s.left==null;
  text('timeLabel',ui.offline?'暂停同步':active?'刷新进度':s.mode?(s.fix?'下次刷新':'下次换图'):photo?'返回轮播':'下次翻页');
  text('countdown',noTimer?'--:--':active?label:asClock(left));
  $('countdown').classList.toggle('working',active);
  progress('meter',noTimer?0:active?(s.stage>=3?(s.stage-2)/(s.nlv||37):0):1-left/total,active&&!(s.stage>=3));
  const refreshing=active&&(s.busy||s.fl||ui.action);
  const stale=ui.lastShot!==s.rev&&ui.lastShot>=0&&!ui.offline;
  show('shotmask',refreshing||stale);
  text('shotmsk',refreshing?label:stale?'正在更新预览':'');
  show('job',active&&ui.tab!=='home');
  text('jobt',label);
  for(const el of all('.slow')) el.disabled=ui.offline||waiting||iBusy;
  $('pinCurrent').disabled=!!(ui.offline||s.pending||stale);
  $('shotreload').disabled=ui.offline||ui.shotBusy||!s.rev;
}
async function runScreen(url,title) {
  if(!canStart()) return false;
  const current={title,rev:ui.state.rev,started:Date.now(),sent:false};
  ui.action=current;
  drawTimer();
  const ok=await act(url,false);
  if(!ok){ui.action=null;drawTimer();return false}
  current.sent=true;
  if(ui.tab!=='home') navigate('home');
  return true;
}
async function setMode(mode) {
  if(!canStart()||ui.state.mode===mode) return;
  if(!mode&&ui.dirty.order) {toast('请先保存或撤销轮播设置');navigate('rotation');return}
  if(!await ask('切换到'+MODES[mode]+'？',mode?'将刷新整屏并从图库显示一张照片，通常需要 40 多秒。':'将刷新整屏，从已启用的第一个信息页开始播放。','切换模式')) return;
  await runScreen('/api/cast?mode='+(mode?'frame':'info'),'正在切换模式');
}

let currentShotURL='';
async function shot(force=false) {
  const rev=ui.state?.rev;
  if(ui.shotBusy||ui.offline||document.hidden||!rev||(!force&&ui.lastShot===rev))return;
  ui.shotBusy=true;
  $('shotreload').disabled=true;
  try {
    const blob=await request('/api/shot?t='+Date.now(),{binary:true});
    const url=URL.createObjectURL(blob);
    const old=currentShotURL;
    const probe=new Image();
    probe.src=url;
    try {await probe.decode()} catch(e){URL.revokeObjectURL(url);throw e}
    if(ui.state.rev!==rev){URL.revokeObjectURL(url);return}
    currentShotURL=url;
    $('shot').src=url;
    if($('zoom').open) $('zimg').src=url;
    if(old) URL.revokeObjectURL(old);
    ui.lastShot=rev;
    show('shot',true);show('shotEmpty',false);
  } catch(e) {
    text('shotEmpty','预览暂不可用，稍后自动重试');
    if(force)toast('预览获取失败，请稍后重试');
  } finally {ui.shotBusy=false;drawTimer()}
}
function expand() {
  if(!currentShotURL){shot(true);return}
  $('zimg').src=currentShotURL;$('zoom').showModal();
}
function connection(state,label){
  $('online').className=state;text('online',label);
  show('offline',state==='err');
}
async function poll() {
  if(document.hidden||ui.polling||iBusy||files.transferring) return;
  ui.polling=true;ui.requested=Date.now();
  const generation=ui.generation;
  let s;
  try {
    s=await request('/api/state',{},9000);
    if(s?.rev==null)throw new Error('设备状态无效');
  } catch(e) {
    if(++ui.failures>1||!ui.state) {
      ui.offline=true;connection('err','离线');drawTimer();
    } else connection('','连接不稳');
    return;
  } finally {ui.polling=false}
  if(ui.generation!==generation)return;
  const prev=ui.state;
  const reconnect=ui.offline;
  if(prev&&(s.up<prev.up||s.rev<prev.rev)) {
    ui.lastShot=-1;ui.action=null;
    if($('zoom').open)$('zoom').close();
    if(currentShotURL)URL.revokeObjectURL(currentShotURL);
    currentShotURL='';
    show('shot',false);show('shotEmpty',true);
    text('shotEmpty','正在获取屏幕预览…');
    resetGallery();
  }
  ui.offline=false;ui.failures=0;ui.synced=Date.now();ui.state=s;
  connection('ok','设备在线');
  if(ui.action?.sent) {
    const a=ui.action;
    if(s.rev!==a.rev&&!s.busy&&!s.pending)ui.action=null;
    else if(!s.busy&&!s.pending&&Date.now()-a.started>12000) {
      ui.action=null;toast('暂未收到新画面，请检查设备状态');
    }
  }
  render(s);
  if(reconnect && ui.tab==='device')fsLoad();
  if(ui.tab==='files' && (reconnect||!prev||s.up<prev.up))readFiles();
  if(ui.tab==='home')shot();
  galleryState(s,prev,reconnect);
}
function navigate(tab) {
  if(location.hash==='#'+tab) route();
  else location.hash=tab;
}
function route() {
  const name=location.hash.slice(1);
  const tab=['home','gallery','rotation','device','files'].includes(name)?name:'home';
  ui.tab=tab;
  for(const d of all('dialog[open]'))if(d.id!=='fileTransfer')d.close();
  for(const v of all('.view')) v.hidden=v.id!=='pane-'+tab;
  for(const a of all('nav a')) {
    if(a.hash==='#'+(tab==='files'?'device':tab))a.setAttribute('aria-current','page');
    else a.removeAttribute('aria-current');
  }
  window.scrollTo(0,0);
  drawTimer();
  if(tab==='device'&&!ui.offline)fsLoad();
  filesRoute();
  if(tab==='home')shot();
  galleryRoute();
}
function render(s) {
  const frame=!!s.mode;
  text('addr',s.ip||'');
  text('signal',s.rssi+' dBm');
  text('uptime',uptime(s.up));
  text('storage',s.sdt?size(s.sdu)+' / '+size(s.sdt):'未挂载');
  if(!s.rev)text('shotEmpty',s.busy?'第一幅画面完成后会自动显示':'正在等待屏幕预览…');
  text('current',!s.rev&&s.busy?'正在准备首屏':s.page===7?(s.cur||'未能显示照片，请检查图库'):(PAGES[s.page]||'正在启动'));
  $('current').title=$('current').textContent;
  const pin=$('pinCurrent'),fixed=s.cur&&s.cur===s.fix;
  show('pinCurrent',frame&&!!s.cur);
  pin.querySelector('span').textContent=fixed?'取消固定':'固定此图';
  pressed(pin,fixed);
  show('upNext',!frame);
  if(!frame){
    const seq=String(s.seq||'0').split(',').map(Number);
    const next=seq[(seq.indexOf(s.page)+1)%seq.length];
    text('upNext',s.page===7?'临时显示':seq.length===1?'单页播放':'下一页 · '+PAGES[next]);
  }
  show('frameActions',frame);show('infoActions',!frame);
  show('quick',frame);show('jump',!frame);
  show('startInfo',frame);
  show('cityApply',!frame);show('cdApply',!frame);
  pressed($('mb-frame'),frame);pressed($('mb-info'),!frame);
  text('modehint',frame?(s.fix?'已固定照片':'随机播放'):'按顺序播放');
  $('modehint').title=frame&&s.fix?s.fix:'';
  text('rotationState',frame?'当前为电子相框':'正在轮播');
  text('intervalText','停留 '+duration(frame?s.ieve:s.turn));
  $('intervalBtn').disabled=s.pending;
  all('#pgs button').forEach(b=>{
    const selected=s.page===Number(b.dataset.n);
    b.classList.toggle('on',selected);pressed(b,selected);
  });
  const warning=s.save===-1?'SD 卡写入失败，设置可能在重启后丢失，请检查存储后重试。':s.save===-2?'未能获取天气位置，请检查城市名和网络。':'';
  text('savewarn',warning);show('savewarn',!!warning);
  syncForms(s);renderDevice(s);drawTimer();
}

// Local drafts survive status polls, queued writes, and failed SD saves.
const fields={city:['city'],cd:['pay','cdn','cdd'],order:['turn']};
let order=[],mask=ALL_PAGES;
function fieldStamp(group) {
  return JSON.stringify([fields[group].map(id=>$(id).value),group==='order'?order:null]);
}
async function saveGroup(group,url,matches) {
  if(ui.saving[group])return;
  const snapshot=fieldStamp(group);
  const entry={snapshot,matches};
  ui.dirty[group]=true;
  ui.saving[group]=entry;
  updateDraftButtons();
  if(await act(url,'已提交，等待设备确认')) entry.sent=true;
  else delete ui.saving[group];
  updateDraftButtons();
}
function updateDraftButtons() {
  $('saveRotation').disabled=!ui.dirty.order||!!ui.saving.order;
  show('resetRotation',ui.dirty.order&&!ui.saving.order);
  for(const group of ['city','cd']) for(const end of ['Save','Apply'])
    $(group+end).disabled=!!ui.saving[group]||(end==='Apply'&&inProgress());
}
function syncForms(s) {
  if(s.pending)return;
  const values={city:s.city||'',pay:s.pay||15,cdn:s.cdn||'',cdd:s.cdd||'',turn:s.turn};
  for(const [group,ids] of Object.entries(fields)) {
    const saving=ui.saving[group];
    if(saving?.sent) {
      delete ui.saving[group];
      if(saving.matches(s)&&s.save!==-1) {
        if(fieldStamp(group)===saving.snapshot)ui.dirty[group]=false;
        toast('设置已保存');
      } else if(s.save>=0)toast('设备设置发生变化，已保留你的修改');
    }
    if(ui.dirty[group]||ui.saving[group])continue;
    for(const id of ids)if(document.activeElement!==$(id))$(id).value=values[id];
    if(group==='order'&&(mask!==s.pm||order.join(',')!==s.seq)) {
      mask=s.pm||ALL_PAGES;
      order=(s.seq||'').split(',').filter(Boolean).map(Number);
      picksDraw();
    }
  }
  updateDraftButtons();
}
function picksDraw() {
  const ids=PAGES.map((_,i)=>i);
  const active=ids.filter(i=>mask&(1<<i));
  order=Array.from(new Set(order.concat(active))).filter(i=>active.includes(i));
  const box=$('picks');
  box.replaceChildren();
  text('pageCount',order.length+' / '+PAGES.length);
  for(const id of order.concat(ids.filter(i=>!active.includes(i)))) {
    const pos=order.indexOf(id),name=PAGES[id];
    const row=element('div',pos<0?'pick off':'pick');
    row.append(element('span','',pos<0?'–':pos+1),element('span','',name),element('span','push'));
    if(pos>=0)for(const dir of [-1,1]) {
      const b=arrow((dir<0?'上移':'下移')+name,dir<0?'up':'down',()=>pickMove(id,dir));
      b.disabled=pos+dir<0||pos+dir>=order.length;
      b.id='mv'+id+'-'+dir;
      row.append(b);
    }
    const toggle=button('','switch',()=>pickToggle(id));
    toggle.setAttribute('role','switch');
    toggle.setAttribute('aria-label',name+'参与轮播');
    toggle.setAttribute('aria-checked',String(pos>=0));
    toggle.id='pick'+id;
    row.append(toggle);box.append(row);
  }
}
function orderChanged(id,focus) {
  ui.dirty.order=true;
  picksDraw();updateDraftButtons();
  const target=$(focus);
  (target&&!target.disabled?target:$('pick'+id)).focus({preventScroll:true});
}
function pickMove(id,d) {
  const i=order.indexOf(id),to=i+d;
  if(i<0||to<0||to>=order.length)return;
  [order[i],order[to]]=[order[to],order[i]];
  orderChanged(id,'mv'+id+'-'+d);
}
function pickToggle(id) {
  if(!(mask^(1<<id))){toast('至少保留一个轮播页面');return}
  mask^=1<<id;
  orderChanged(id,'pick'+id);
}
function saveRotation() {
  if(!valid('turn'))return;
  const pm=mask,seq=order.join(','),turn=Number($('turn').value);
  saveGroup('order','/api/pages?mask='+pm+'&seq='+seq+'&turn='+turn,
    s=>s.pm===pm&&s.seq===seq&&s.turn===turn);
}
function setCity(apply) {
  const city=$('city').value.trim();
  if(!city||bytes(city)>39){toast('请输入城市名，最多 39 字节');return}
  saveGroup('city','/api/city?name='+encode(city)+'&apply='+Number(apply),s=>s.city===city);
}
function setCd(apply) {
  const pay=Number($('pay').value),name=$('cdn').value.trim(),date=$('cdd').value;
  if(!valid('pay')||!valid('cdd'))return;
  if(bytes(name)>15){toast('事件名称过长，最多 15 字节');return}
  saveGroup('cd','/api/cd?pay='+pay+'&name='+encode(name)+'&date='+encode(date)+'&apply='+Number(apply),
    s=>s.pay===pay&&(s.cdn||'')===name&&(s.cdd||'')===date);
}
function updatePreset() {
  for(const b of all('#presets button'))pressed(b,Number(b.value)===Number($('iev').value));
}
function openInterval() {
  if(!ui.state)return;
  const frame=!!ui.state.mode,field=$('iev');
  if(!frame&&ui.dirty.order){navigate('rotation');toast('请在轮播设置中一起调整停留时间');return}
  $('interval').dataset.mode=String(ui.state.mode);
  text('intervalTitle',frame?'照片停留时间':'信息页停留时间');
  text('ievUnit',frame?'分钟':'秒');
  text('intervalHint',frame?'可设 1 至 1440 分钟。保存后重新计时，刷新照片另需约 40 秒。':'可设 30 至 3600 秒。停留时间从本页显示完成后开始计算。');
  field.min=frame?1:30;field.max=frame?1440:3600;
  field.value=frame?Math.max(1,Math.round(ui.state.ieve/60)):ui.state.turn;
  $('presets').replaceChildren();
  for(const v of frame?[1,5,10,30,60,1440]:[30,60,180,300,600,1800]) {
    const b=button(duration(frame?v*60:v),'',()=>{field.value=v;updatePreset()});
    b.value=v;$('presets').append(b);
  }
  updatePreset();$('interval').showModal();
}
async function setIev() {
  if(!valid('iev'))return;
  const frame=!!ui.state.mode;
  if(Number($('interval').dataset.mode)!==ui.state.mode) {
    $('interval').close();toast('播放模式已变化，请重新设置');return;
  }
  $('ievSave').disabled=true;
  const url=frame?'/api/imgevery?sec=':'/api/turn?sec=';
  const ok=await act(url+(Number($('iev').value)*(frame?60:1)),false);
  $('ievSave').disabled=false;
  if(ok){$('interval').close();toast('已提交停留时间')}
}

const COLORS=[['auto','自动'],['255,0,0','红色'],['0,255,0','绿色'],['0,0,255','蓝色'],['255,120,0','橙色'],['150,0,255','紫色'],['255,255,255','白色']];
function buildControls() {
  for(const id of PAGES.keys()) {
    const b=button(PAGES[id],'btn slow',()=>runScreen('/api/page?n='+(id+1),'正在显示'+PAGES[id]));
    b.dataset.n=id;
    $('pgs').append(b);
  }
  for(const [c,label] of COLORS) {
    const b=button(c==='auto'?label:'',c==='auto'?'btn':'color',()=>act('/api/led?color='+c,'已选择'+label));
    b.dataset.color=c;b.setAttribute('aria-label',label);b.title=label;
    if(c!=='auto') b.style.setProperty('--color','rgb('+c+')');
    $('colors').append(b);
  }
}
function renderMemory(s) {
  function meter(id,total,free,low,block) {
    const available=Number.isFinite(total)&&total>0&&Number.isFinite(free);
    const pct=available?Math.max(0,Math.min(1,1-free/total)):0;
    text(id+'Ratio',available?'已用 '+Math.round(pct*100)+'%':'');
    text(id+'Amount',available?'可用 '+size(free)+' / '+size(total):
      total===0?'未检测到':Number.isFinite(free)?'可用 '+size(free):'—');
    text(id+'More',available?'最低可用 '+size(low)+' · 最大连续块 '+size(block):'');
    progress(id+'Bar',pct);
  }
  meter('heap',s.heap,s.free,s.heapMin,s.heapMax);
  meter('ps',s.psram,s.psFree,s.psMin,s.psMax);
  const app=s.appCap>0 && s.appSize>0 && s.appSize<=s.appCap;
  text('flashInfo',size(s.flash)+(s.flashHz?' · '+s.flashHz/1e6+' MHz':''));
  text('appAmount',app?'程序占用 '+size(s.appSize)+' / '+size(s.appCap):'—');
  progress('appBar',app?s.appSize/s.appCap:0);
  text('appMore',app?'当前应用分区剩余 '+size(s.appCap-s.appSize):'');
  text('diskSpace',s.sdt?'可用 '+size(s.sdt-s.sdu)+' / '+size(s.sdt):'');
}
function renderDevice(s) {
  renderMemory(s);
  const cards=$('cards');
  const entries=[
    ['显示屏','7.5″ · 800 × 480'],['控制器','ESP32-S3'],['局域网地址',s.ip],
    ['显示模式',MODES[s.mode]],['连续运行',uptime(s.up)]
  ];
  if(!cards.childElementCount)for(const [name] of entries) {
    const row=element('div');row.append(element('dt','',name),element('dd'));cards.append(row);
  }
  entries.forEach(([,v],i)=>{cards.children[i].lastElementChild.textContent=v});
  text('wifist',s.ssid||'未连接');text('wifiSignal',s.rssi+' dBm');
  if(document.activeElement!==$('bright')) {
    $('bright').value=s.bright;text('brightv',Math.round(s.bright/2.55)+'%');
  }
  const color=s.led||'auto';
  text('ledName',COLORS.find(x=>x[0]===color)?.[1]||'自定义颜色');
  for(const b of $('colors').children)pressed(b,b.dataset.color===color);
  if(!s.pending&&document.activeElement!==$('market'))$('market').value=s.live?'1':'0';
}
let fsTicket=0;
async function fsLoad(attempt=0) {
  const ticket=++fsTicket;
  text('flab','正在读取存储用量…');
  try {
    const disk=await request('/api/fs');
    if(ticket!==fsTicket||ui.tab!=='device')return;
    if(!disk.items){
      text('flab',attempt<4?'SD 卡正忙，稍后自动重试…':'暂时读不到 SD 卡，请检查后刷新');
      if(attempt<4)setTimeout(()=>{if(ticket===fsTicket&&ui.tab==='device')fsLoad(attempt+1)},3000);
      return;
    }
    const pct=disk.total?disk.used/disk.total:0;
    progress('fbar',pct);
    text('flab','已用 '+size(disk.used)+' / '+size(disk.total)+' · '+(pct*100).toFixed(1)+'%');
    const table=$('fst');table.replaceChildren();
    const names={'/config.json':'设备配置','/fonts':'字体','/quotes':'金句','/img':'图库','/quotes/cache.txt':'金句缓存','/boot.log':'运行日志'};
    for(const item of disk.items){
      const tr=element('tr');tr.title=item.n;
      tr.append(element('td','',(names[item.n]||item.n)+(item.c?' · '+item.c+' 项':'')),element('td','',size(item.s)));
      table.append(tr);
    }
  }catch(e){if(ticket===fsTicket)text('flab',e.message)}
}
async function scan() {
  const nets=$('nets');
  $('scan').disabled=true;text('nets','正在扫描 2.4 GHz 网络…');
  try {
    const a=await request('/api/wifi/scan',{},20000);
    text('nets',a.length?'':'没有扫描到 Wi-Fi，可以手动填写名称');
    for(const n of a.sort((a,b)=>b.rssi-a.rssi)) {
      const row=button('','',()=>{$('ssid').value=n.ssid;$('pw').value='';$('pw').focus()});
      row.append(element('span','ell',n.ssid),element('small','',n.rssi+' dBm · '+(n.enc?'加密':'开放')));
      nets.append(row);
    }
  }catch(e){text('nets',e.message)}
  finally{$('scan').disabled=false}
}
async function wifi() {
  const ssid=$('ssid').value,pass=$('pw').value;
  if(!ssid||bytes(ssid)>32||bytes(pass)>63){toast('网络名限 1 至 32 字节，密码最多 63 字节');return}
  if(!await ask('更换 Wi-Fi 并重启？','设备将连接“'+ssid+'”。请核对密码，若无法联网，可能需要取出 SD 卡修改配置。','保存并重启'))return;
  $('wifiSave').disabled=true;
  const ok=await act('/api/wifi/connect','配网已提交，更改保存后设备将重启',{method:'POST',body:new URLSearchParams({ssid,pass})});
  if(ok){
    $('pw').value='';$('pw').type='password';pressed($('showPass'),false);
    $('showPass').setAttribute('aria-label','显示密码');$('wifiDetails').open=false;
  }
  $('wifiSave').disabled=false;
}
