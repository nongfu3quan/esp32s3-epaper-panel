'use strict';
// All four scripts share this document. Only the ESP32 is authoritative for
// playback, completion, and persisted settings.
const $ = id => document.getElementById(id);
const all = selector => Array.from(document.querySelectorAll(selector));
const on = (id,event,fn,options) => $(id).addEventListener(event,fn,options);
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
const PAGE_ICONS=['weather','calendar','chart','clock','quote','news'];
function pageIcon(id) {
  const icon=element('span','page-icon');
  icon.innerHTML='<svg aria-hidden="true"><use href="#'+PAGE_ICONS[id]+'"/></svg>';
  return icon;
}
function theme(dark) {
  // The browser may deny storage in private browsing or a local preview.
  document.documentElement?.classList.toggle('dark',dark);
  pressed($('theme'),dark);
  $('theme').title=dark?'切换到浅色模式':'切换到深色模式';
  $('themeColor').setAttribute('content',dark?'#13151f':'#f6f7fb');
}
function initTheme() {
  let dark=!!window.matchMedia?.('(prefers-color-scheme: dark)').matches;
  try {
    const pref=localStorage.getItem('ink-theme');
    if(pref)dark=pref==='dark';
  }catch{}
  theme(dark);
  click('theme',()=>{
    const on=$('theme').getAttribute('aria-pressed')!=='true';
    theme(on);
    try{localStorage.setItem('ink-theme',on?'dark':'light')}catch{}
  });
}
const ALL_PAGES=(1<<PAGES.length)-1;
const MODES = ['信息轮播','电子相框'];
const ui = {
  state:null, tab:'home', synced:0, requested:0, offline:true, failures:0, polling:false,
  generation:0, epoch:0, action:null, lastShot:-1, shotBusy:false, saving:{}, dirty:{}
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
  const value=Math.max(0,Math.min(100,n*100))+'%';
  if(id==='meter')meter.style.setProperty('--pct',value);
  else meter.firstElementChild.style.width=value;
}

async function request(url,options={},timeout=12000) {
  const ctrl=new AbortController();
  const timer=setTimeout(()=>ctrl.abort(),timeout);
  try {
    const response=await fetch(url,{cache:'no-store',...options,signal:ctrl.signal});
    if(!response.ok) {
      const detail=await response.text();
      const known={409:'已存在同名照片',413:'照片太大',503:'设备正忙，请稍后重试',507:'内存不足或 SD 卡写入失败'};
      const err=new Error(known[response.status]||detail||'设备返回 '+response.status);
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
  updateUploadControls();
  const photo=s.page===7;
  const total=s.mode?s.ieve:photo?15:s.turn;
  const waiting=inProgress(s),active=waiting&&!ui.offline;
  const label=stageLabel(s);
  const left=Math.max(0,(s.left??0)-(Date.now()-ui.synced)/1000);
  const noTimer=ui.offline||s.left==null;
  text('timeLabel',ui.offline?'暂停同步':active?'刷新进度':s.mode?(s.fix?'下次刷新':'下次换图'):photo?'返回轮播':'下次翻页');
  text('countdown',noTimer?'--:--':active?label:asClock(left));
  $('countdown').classList.toggle('working',active);
  $('countdown').classList.toggle('long',left>=3600);
  progress('meter',noTimer?0:active?(s.stage>=3?(s.stage-2)/(s.nlv||37):0):1-left/total,active&&!(s.stage>=3));
  const refreshing=active&&(s.busy||s.fl||ui.action);
  const stale=ui.lastShot!==s.rev&&ui.lastShot>=0&&!ui.offline;
  show('shotmask',refreshing||stale);
  text('shotmsk',refreshing?label:stale?'正在更新预览':'');
  show('job',active&&ui.tab!=='home');
  text('jobt',label);
  for(const el of all('.slow')) el.disabled=ui.offline||waiting||iBusy;
  const locked=ui.offline||waiting||stale||iBusy||!s.rev;
  $('pinCurrent').disabled=locked||library.fixing;
  $('editCurrent').disabled=locked||library.readingPhoto;
  $('shotreload').disabled=ui.offline||ui.shotBusy||iBusy||!s.rev;
  $('shotreload').classList.toggle('loading',ui.shotBusy);
  $('expand').disabled=$('shotwrap').disabled=!currentShotURL;
  $('intervalBtn').disabled=ui.offline||s.pending||iBusy;
  if($('imgv').open)detailControls();
  $('reloadGallery').disabled=library.loading||iBusy||ui.offline;
  $('unpin').disabled=library.fixing||s.pending||iBusy||ui.offline;
  updateDraftButtons();
}
async function runScreen(url,title) {
  if(!canStart()) return false;
  const from=ui.tab;
  const current={title,rev:ui.state.rev,started:Date.now(),sent:false};
  ui.action=current;
  drawTimer();
  const ok=await act(url,false);
  if(!ok){ui.action=null;drawTimer();return false}
  current.sent=true;
  if(ui.tab===from&&from!=='home') navigate('home');
  return true;
}
async function setMode(mode) {
  if(!canStart()||ui.state.mode===mode) return;
  if(!mode&&ui.dirty.order) {
    if(ui.tab!=='rotation'){navigate('rotation');toast('请先确认轮播顺序和停留时间');return}
    if(ui.saving.order||!valid('turn'))return;
    const draft=fieldStamp('order');
    if(!await ask('保存并开始轮播？','设备确认保存后，将从「'+PAGES[order[0]]+'」开始轮播。','保存并开始'))return;
    if(ui.tab==='rotation'&&draft===fieldStamp('order')&&canStart())saveRotation(true);
    return;
  }
  const message=mode?'将从图库显示一张照片，整屏刷新约需 40 秒。':'将从已启用的第一个信息页开始播放。';
  if(!await ask('切换到'+MODES[mode]+'？',message,'切换模式'))return;
  if(ui.state.mode!==mode)await runScreen('/api/cast?mode='+(mode?'frame':'info'),'正在切换模式');
}

let currentShotURL='';
async function shot(force=false) {
  const rev=ui.state?.rev;
  if(ui.shotBusy||ui.offline||document.hidden||!rev||(!force&&ui.lastShot===rev))return;
  ui.shotBusy=true;
  const epoch=ui.epoch;
  $('shotreload').disabled=true;
  $('shotreload').classList.add('loading');
  try {
    const blob=await request('/api/shot?t='+Date.now(),{binary:true});
    const url=URL.createObjectURL(blob);
    const old=currentShotURL;
    const probe=new Image();
    probe.src=url;
    try {await probe.decode()} catch(e){URL.revokeObjectURL(url);throw e}
    if(ui.state.rev!==rev||epoch!==ui.epoch){URL.revokeObjectURL(url);return}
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
  if(document.hidden||ui.polling||iBusy) return;
  ui.polling=true;ui.requested=Date.now();
  const generation=ui.generation;
  let s;
  try {
    s=await request('/api/state',{},9000);
    if(s?.rev==null)throw new Error('设备状态无效');
  } catch(e) {
    if(++ui.failures>1||!ui.state) {
      if(ui.saving.order)ui.saving.order.start=false;
      ui.offline=true;connection('err','离线');drawTimer();
    } else connection('','连接不稳');
    return;
  } finally {ui.polling=false}
  if(ui.generation!==generation)return;
  const prev=ui.state;
  const reconnect=ui.offline;
  if(prev&&(s.up<prev.up||s.rev<prev.rev)) {
    ui.epoch++;
    ui.lastShot=-1;ui.action=null;
    if(ui.saving.order)ui.saving.order.start=false;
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
  if(ui.tab==='home')shot();
  galleryState(s,prev,reconnect);
}
function navigate(tab) {
  if(location.hash==='#'+tab) route();
  else location.hash=tab;
}
function route() {
  const name=location.hash.slice(1);
  const tab=['home','gallery','rotation','device'].includes(name)?name:'home';
  if(tab!=='rotation'&&ui.saving.order)ui.saving.order.start=false;
  if(tab!=='gallery'){
    $('pane-gallery').classList.remove('dragging');
    if(iBusy)castUpload=false;
  }
  if(ui.tab!==tab&&library.readingPhoto)releaseDetail();
  ui.tab=tab;
  for(const d of all('dialog[open]'))if(!(d.id==='crop'&&iBusy))d.close();
  for(const v of all('.view')) v.hidden=v.id!=='pane-'+tab;
  for(const a of all('nav a')) {
    if(a.hash==='#'+tab)a.setAttribute('aria-current','page');
    else a.removeAttribute('aria-current');
  }
  window.scrollTo(0,0);
  drawTimer();
  if(tab==='device'&&!ui.offline)fsLoad();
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
  $('currentIcon').setAttribute('href','#'+(PAGE_ICONS[s.page]||'photo'));
  show('currentActions',frame&&s.page===7&&!!s.cur);
  show('pinCurrent',frame&&s.page===7&&!!s.cur);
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
  $('modeIcon').setAttribute('href',frame?(s.fix?'#pin':'#shuffle'):'#stack');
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
function draftValues(s) {
  return {city:s.city||'',pay:s.pay||15,cdn:s.cdn||'',cdd:s.cdd||'',turn:s.turn};
}
function draftChange(group) {
  const s=ui.state,values=s&&draftValues(s);
  ui.dirty[group]=!s||!!ui.saving[group]||s.save===-1||
    fields[group].some(id=>String($(id).value)!==String(values[id]))||
    (group==='order'&&(mask!==s.pm||order.join(',')!==s.seq));
  updateDraftButtons();
}
async function saveGroup(group,url,matches,start=false) {
  if(ui.saving[group])return;
  const snapshot=fieldStamp(group);
  const entry={snapshot,matches,start};
  ui.dirty[group]=true;
  ui.saving[group]=entry;
  updateDraftButtons();
  if(await act(url,'已提交，等待设备确认')) entry.sent=true;
  else delete ui.saving[group];
  updateDraftButtons();
}
function updateDraftButtons() {
  const dirty=Object.values(ui.dirty).some(Boolean);
  show('dirtySummary',dirty);
  $('navRotation').classList.toggle('dirty',dirty);
  $('navRotation').setAttribute('aria-label',dirty?'信息轮播，有未保存的更改':'信息轮播');
  const locked=ui.offline||iBusy;
  for(const group of Object.keys(fields)){
    const saving=!!ui.saving[group],draft=group+'Draft';
    text(draft,saving?'等待设备确认':'未保存');
    show(draft,ui.dirty[group]);
    $(draft).classList.toggle('saving',saving);
    show(group==='order'?'resetRotation':group+'Reset',ui.dirty[group]&&!saving);
    if(group!=='order'){
      $(group+'Save').disabled=locked||saving||!ui.dirty[group];
      $(group+'Apply').disabled=locked||saving||inProgress();
    }
  }
  $('saveRotation').disabled=locked||!ui.dirty.order||!!ui.saving.order;
  $('startInfo').disabled=locked||inProgress()||!!ui.saving.order;
  text('startLabel',ui.dirty.order?'保存并开始':'开始轮播');
}
function syncForms(s) {
  if(s.pending)return;
  const values=draftValues(s);
  for(const [group,ids] of Object.entries(fields)) {
    const saving=ui.saving[group];
    if(saving?.sent) {
      delete ui.saving[group];
      if(saving.matches(s)&&s.save!==-1&&!(group==='city'&&s.save===-2)) {
        const unchanged=fieldStamp(group)===saving.snapshot;
        if(unchanged)ui.dirty[group]=false;
        if(saving.start&&unchanged&&s.save===1&&s.mode===1&&ui.tab==='rotation'&&!inProgress()&&!iBusy)
          runScreen('/api/cast?mode=info','正在开始轮播');
        else toast(unchanged?'设置已保存':'已保存上一份设置，当前修改还未保存');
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
    const label=element('span','pick-name');
    label.append(pageIcon(id),name);
    row.append(element('span','',pos<0?'–':pos+1),label,element('span','push'));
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
  picksDraw();draftChange('order');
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
function saveRotation(start=false) {
  if(!valid('turn'))return;
  const pm=mask,seq=order.join(','),turn=Number($('turn').value);
  saveGroup('order','/api/pages?mask='+pm+'&seq='+seq+'&turn='+turn,
    s=>s.pm===pm&&s.seq===seq&&s.turn===turn,start===true);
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
  // Keep a seconds-based interval set by another client exact when reopening.
  const minutes=frame&&ui.state.ieve%60===0;
  if(!frame&&ui.dirty.order){navigate('rotation');toast('请在轮播设置中一起调整停留时间');return}
  $('interval').dataset.mode=String(ui.state.mode);
  text('intervalTitle',frame?'照片停留时间':'信息页停留时间');
  $('interval').dataset.unit=minutes?'60':'1';
  text('ievUnit',minutes?'分钟':'秒');
  const hint=minutes?'可设 1 至 1440 分钟。':'可设 30 至 86400 秒。';
  text('intervalHint',frame?hint+'保存后重新计时，刷新照片另需约 40 秒。':'可设 30 至 3600 秒。停留时间从本页显示完成后开始计算。');
  field.min=minutes?1:30;field.max=minutes?1440:frame?86400:3600;
  field.value=frame?ui.state.ieve/(minutes?60:1):ui.state.turn;
  $('presets').replaceChildren();
  for(const sec of frame?[60,300,600,1800,3600,86400]:[30,60,180,300,600,1800]) {
    const v=sec/(minutes?60:1);
    const b=button(duration(sec),'',()=>{field.value=v;updatePreset()});
    b.value=v;$('presets').append(b);
  }
  updatePreset();$('interval').showModal();
}
async function setIev() {
  if($('ievSave').disabled||!valid('iev'))return;
  const frame=!!ui.state.mode;
  if(Number($('interval').dataset.mode)!==ui.state.mode) {
    $('interval').close();toast('播放模式已变化，请重新设置');return;
  }
  $('ievSave').disabled=true;
  const url=frame?'/api/imgevery?sec=':'/api/turn?sec=';
  const ok=await act(url+(Number($('iev').value)*Number($('interval').dataset.unit)),false);
  $('ievSave').disabled=false;
  if(ok){$('interval').close();toast('已提交停留时间')}
}

const COLORS=[['auto','自动'],['255,0,0','红色'],['0,255,0','绿色'],['0,0,255','蓝色'],['255,120,0','橙色'],['150,0,255','紫色'],['255,255,255','白色']];
function buildControls() {
  for(const id of PAGES.keys()) {
    const b=button('','btn slow',()=>runScreen('/api/page?n='+(id+1),'正在显示'+PAGES[id]));
    b.append(pageIcon(id),PAGES[id]);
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
function renderDevice(s) {
  const cards=$('cards');
  const entries=[
    ['显示屏','7.5″ · 800 × 480'],['控制器','ESP32-S3'],['局域网地址',s.ip],
    ['固件标识',s.firmware?.slice(0,12)||'—'],['显示模式',MODES[s.mode]],
    ['连续运行',uptime(s.up)],['空闲内存',size(s.free)]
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
  $('fsReload').classList.add('loading');
  $('fsReload').disabled=$('reloadDevice').disabled=true;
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
  finally {
    if(ticket===fsTicket){
      $('fsReload').classList.remove('loading');
      $('fsReload').disabled=$('reloadDevice').disabled=false;
    }
  }
}
async function scan() {
  const nets=$('nets');
  if($('scan').disabled||wifiWaiting)return;
  $('scan').disabled=true;text('nets','正在扫描 2.4 GHz 网络…');
  try {
    const a=await request('/api/wifi/scan',{},20000);
    text('nets',a.length?'':'没有扫描到 Wi-Fi，可以手动填写名称');
    const seen=new Set();
    for(const n of a.sort((a,b)=>b.rssi-a.rssi)) {
      if(!n.ssid||seen.has(n.ssid))continue;
      seen.add(n.ssid);
      const row=button('','',()=>{$('ssid').value=n.ssid;$('pw').value='';$('pw').focus()});
      row.append(element('span','ell',n.ssid),element('small','',n.rssi+' dBm · '+(n.enc?'加密':'开放')));
      row.disabled=wifiWaiting;
      nets.append(row);
    }
  }catch(e){text('nets',e.message)}
  finally{$('scan').disabled=wifiWaiting}
}
const pairing=location.pathname==='/setup';
let wifiWaiting=false;
function wifiBusy(value) {
  wifiWaiting=value;
  for(const id of ['wifiSave','scan','ssid','pw'])$(id).disabled=value;
  for(const b of all('#nets button'))b.disabled=value;
  text('wifiSave',value?'正在试连…':'试连并保存');
}
function wifiNote(message,failed=false) {
  show('wifiResult',true);
  $('wifiResult').classList.toggle('danger',failed);
  text('wifiResult',message);
}
async function wifiStatus(start,initial=false) {
  if(!wifiWaiting)return;
  let result;
  try{result=await request('/api/wifi/status',{},3500)}catch{}
  if(initial&&(!result||result.step==='idle')){
    wifiBusy(false);
    scan();
    return;
  }
  if(result?.step==='connected'&&result.ip&&result.ip!=='0.0.0.0') {
    wifiBusy(false);
    wifiNote('已连接。请让手机加入同一网络，打开 http://'+result.ip+'/ 继续操作。');
    $('wifiDetails').open=false;
    if(pairing)show('pairIntro',false);
    return;
  }
  if(result?.step==='failed')wifiNote('未连上网络。请核对网络名称和密码，原配置已保留。',true);
  else if(result?.step==='storage')wifiNote('已连上网络，但 SD 卡未能保存设置。请检查卡后重试。',true);
  else if(result?.step==='idle')wifiNote('当前网络设置未改变。');
  else if(Date.now()-start<45000){
    if(initial)wifiNote('正在试连，请保持连接。');
    setTimeout(()=>wifiStatus(start),1300);
    return;
  }
  else wifiNote('暂时无法确认结果。请查看墨屏，成功后用屏幕上的地址打开控制台。若热点已关闭且仍未联网，请重启墨屏重新配网。',true);
  wifiBusy(false);
  if(initial)scan();
}
async function wifi() {
  if(wifiWaiting||$('wifiSave').disabled)return;
  const ssid=$('ssid').value,pass=$('pw').value;
  if(!ssid||bytes(ssid)>32||bytes(pass)>63||ssid.includes('\0')||pass.includes('\0')){
    wifiNote('网络名限 1 至 32 字节，密码最多 63 字节。',true);return;
  }
  if(!pairing&&!await ask('更换 Wi-Fi？','将试连“'+ssid+'”。成功后会保存并重启，失败会恢复原网络。请在墨屏上查看新地址。','试连并保存'))return;
  wifiBusy(true);
  wifiNote('正在试连，请保持连接。网络切换时可能会短暂断开。');
  try{
    await request('/api/wifi/connect',{method:'POST',headers:{'X-Ink-Setup':'1'},
      body:new URLSearchParams({ssid,pass}),message:true});
    $('pw').value='';
    if($('pw').type==='text')togglePass();
    const start=Date.now();
    setTimeout(()=>wifiStatus(start),1000);
  }catch(e){
    wifiNote(e.message,true);
    wifiBusy(false);
  }
}
