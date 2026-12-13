'use strict';
// 事件绑定与启动。页面本身没有内联 onclick，所有交互都在这里接。
async function togglePin() {
  const s=ui.state;
  if(!s?.cur){toast('当前没有可固定的照片');return}
  const fixed=s.fix===s.cur;
  if(!fixed&&s.fix&&!await ask('更换固定照片？','之后的相框轮次都会显示“'+s.cur+'”。','更换'))return;
  const ok=await act('/api/fix?name='+(fixed?'0':encode(s.cur)),false);
  if(ok)toast(fixed?'已提交取消固定':'已提交固定，下一轮换图生效');
}
function resetOrder() {
  const s=ui.state;
  if(!s)return;
  mask=s.pm||127;
  order=(s.seq||'').split(',').filter(Boolean).map(Number);
  ui.dirty.order=false;
  picksDraw();updateDraftButtons();
  toast('已撤销轮播改动');
}
async function logClear() {
  if(!await ask('清空运行日志？','将清空 /boot.log 与 /boot.log.1，不影响其它设置。','清空',true))return;
  if(await act('/api/log/clear','已提交'))setTimeout(()=>fsLoad(),1200);
}
function togglePass() {
  const field=$('pw'),show=field.type==='password';
  field.type=show?'text':'password';
  pressed($('showPass'),show);
}
let brightTimer;
function setBright() {
  const v=Number($('bright').value);
  text('brightv',Math.round(v/2.55)+'%');
  clearTimeout(brightTimer);
  brightTimer=setTimeout(()=>act('/api/led?bright='+v,'亮度已设为 '+Math.round(v/2.55)+'%'),350);
}
function emptyAction() {
  if(library.total)setFilter('all');
  else openUpload();
}
function bindAll() {
  // 概览
  on('shotreload','click',()=>shot(true));
  on('shotwrap','click',expand);
  click('expand',expand);
  click('pinCurrent',togglePin);
  click('mb-frame',()=>setMode(1));
  click('mb-info',()=>setMode(0));
  click('nextPhoto',()=>runScreen('/api/cast?mode=frame&next=1','正在换一张照片'));
  click('redraw',()=>runScreen('/api/refresh','正在刷新本页'));
  click('intervalBtn',openInterval);
  click('ievSave',setIev);
  on('quickPrev','click',()=>groupStep(-1));
  on('quickNext','click',()=>groupStep(1));
  // 图库
  on('reloadGallery','click',()=>{resetGallery();imgLs()});
  click('unpin',()=>fixPhoto('0'));
  click('emptyAction',emptyAction);
  for(const b of all('[data-filter]'))b.addEventListener('click',()=>setFilter(b.dataset.filter));
  let searchTimer;
  on('search','input',()=>{clearTimeout(searchTimer);searchTimer=setTimeout(displayGallery,120)});
  on('ivprev','click',()=>ivStep(-1));
  on('ivnext','click',()=>ivStep(1));
  click('ivdel',deletePhoto);
  click('ivfix',()=>fixPhoto(library.view));
  click('ivpush',ivPush);
  // 信息轮播
  click('startInfo',()=>setMode(0));
  click('saveRotation',saveRotation);
  click('resetRotation',resetOrder);
  click('citySave',()=>setCity(false));
  click('cityApply',()=>setCity(true));
  click('cdSave',()=>setCd(false));
  click('cdApply',()=>setCd(true));
  on('market','change',e=>act('/api/market?live='+e.target.value,'已提交行情更新方式'));
  click('clearQuote',()=>act('/api/quote/clear','已清除金句缓存'));
  // 设备
  click('reloadDevice',()=>{poll();fsLoad()});
  on('bright','input',setBright);
  click('scan',scan);
  click('wifiSave',wifi);
  click('showPass',togglePass);
  click('fsReload',()=>fsLoad());
  click('logClear',logClear);
  // 通用
  click('retry',()=>poll());
  click('askOK',()=>{$('ask').returnValue='yes';$('ask').close()});
  for(const b of all('[data-close]'))b.addEventListener('click',()=>b.closest('dialog')?.close());
  bindUpload();
  window.addEventListener('hashchange',route);
  document.addEventListener('visibilitychange',()=>{if(!document.hidden){poll();shot()}});
}
function boot() {
  buildControls();
  bindAll();
  route();
  refLoad();
  poll();
  setInterval(poll,3000);
  setInterval(drawTimer,1000);
}
boot();
