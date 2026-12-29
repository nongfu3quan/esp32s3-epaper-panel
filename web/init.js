'use strict';
// 事件绑定与启动。页面本身没有内联 onclick，所有交互都在这里接。
function resetFields(group) {
  if(!ui.state||ui.saving[group])return;
  const values=draftValues(ui.state);
  for(const id of fields[group])$(id).value=values[id];
  ui.dirty[group]=false;
  updateDraftButtons();
  toast('已撤销'+(group==='city'?'位置':'倒计时')+'改动');
}
function resetOrder() {
  const s=ui.state;
  if(!s)return;
  $('turn').value=s.turn;
  mask=s.pm||ALL_PAGES;
  order=(s.seq||'').split(',').filter(Boolean).map(Number);
  ui.dirty.order=false;
  picksDraw();updateDraftButtons();
  toast('已撤销轮播改动');
}
async function logClear() {
  if(!await ask('清空运行日志？','设备上的两份运行日志将被永久删除。照片和设置会保留。','清空',true))return;
  if(await act('/api/log/clear','已清空运行日志'))fsLoad();
}
function togglePass() {
  const field=$('pw'),show=field.type==='password';
  field.type=show?'text':'password';
  pressed($('showPass'),show);
  $('showPass').setAttribute('aria-label',show?'隐藏密码':'显示密码');
}
let brightTimer;
function setBright() {
  const v=Number($('bright').value);
  text('brightv',Math.round(v/2.55)+'%');
  clearTimeout(brightTimer);
  brightTimer=setTimeout(()=>act('/api/led?bright='+v,'亮度已设为 '+Math.round(v/2.55)+'%'),350);
}
function emptyAction() {
  if(library.total){$('search').value='';setFilter('all')}
  else openUpload();
}
function bindAll() {
  // 概览
  on('shotreload','click',()=>shot(true));
  on('shotwrap','click',expand);
  click('expand',expand);
  click('pinCurrent',()=>fixPhoto(ui.state?.cur));
  click('editCurrent',()=>{
    if(!ui.state?.cur||$('editCurrent').disabled)return;
    editStoredPhoto(true);
  });
  click('mb-frame',()=>setMode(1));
  click('mb-info',()=>setMode(0));
  click('nextPhoto',()=>runScreen('/api/cast?mode=frame&next=1','正在换一张照片'));
  click('redraw',()=>runScreen('/api/refresh','正在刷新本页'));
  click('intervalBtn',openInterval);
  click('ievSave',setIev);
  on('iev','input',updatePreset);
  on('iev','keydown',e=>{if(e.key==='Enter'&&!$('ievSave').disabled)setIev()});
  on('quickPrev','click',()=>groupStep(-1));
  on('quickNext','click',()=>groupStep(1));
  // 图库
  on('reloadGallery','click',()=>imgLs(0,true));
  click('unpin',()=>fixPhoto(library.fix));
  click('emptyAction',emptyAction);
  click('clearFilter',()=>{$('search').value='';setFilter('all')});
  for(const b of all('[data-filter]'))b.addEventListener('click',()=>setFilter(b.dataset.filter));
  let searchTimer;
  on('search','input',()=>{clearTimeout(searchTimer);searchTimer=setTimeout(displayGallery,120)});
  let swipe;
  on('photoView','touchstart',e=>{swipe=e.touches.length===1?e.touches[0]:null},{passive:true});
  on('photoView','touchcancel',()=>{swipe=null});
  on('photoView','touchend',e=>{
    const end=e.changedTouches[0];
    if(!swipe||!end||e.touches.length)return;
    const dx=end.clientX-swipe.clientX,dy=end.clientY-swipe.clientY;
    swipe=null;
    if(Math.abs(dx)>48&&Math.abs(dx)>1.5*Math.abs(dy))ivStep(dx<0?1:-1);
  });
  on('ivprev','click',()=>ivStep(-1));
  on('ivnext','click',()=>ivStep(1));
  click('ivdel',deletePhoto);
  click('ivedit',()=>editStoredPhoto());
  click('ivfix',()=>fixPhoto(library.view));
  click('ivpush',ivPush);
  on('imgv','close',()=>{
    releaseDetail();library.view=null;
    $('ivi').removeAttribute('src');thumbStep();
  });
  on('imgv','keydown',e=>{
    if(e.key==='ArrowLeft'||e.key==='ArrowRight'){
      e.preventDefault();ivStep(e.key==='ArrowLeft'?-1:1);
    }
  });
  // 信息轮播
  for(const [group,ids] of Object.entries(fields))for(const id of ids){
    on(id,'input',()=>draftChange(group));
  }
  click('startInfo',()=>setMode(0));
  click('saveRotation',()=>saveRotation());
  click('cityReset',()=>resetFields('city'));
  click('cdReset',()=>resetFields('cd'));
  click('resetRotation',resetOrder);
  click('citySave',()=>setCity(false));
  click('cityApply',()=>setCity(true));
  click('cdSave',()=>setCd(false));
  click('cdApply',()=>setCd(true));
  on('market','change',e=>act('/api/market?live='+e.target.value,'已提交行情更新方式'));
  click('clearQuote',async()=>{
    if(await ask('清除金句缓存？','下次显示金句时将重新获取。','清除',true))
      act('/api/quote/clear','已提交清除缓存请求');
  });
  // 设备
  click('reloadDevice',()=>{poll();fsLoad()});
  on('bright','input',setBright);
  click('fsReload',()=>fsLoad());
  click('logClear',logClear);
  // 通用
  click('retry',()=>poll());
  click('askOK',()=>{$('ask').returnValue='yes';$('ask').close()});
  for(const b of all('[data-close]'))b.addEventListener('click',()=>b.closest('dialog')?.close());
  for(const d of all('dialog'))d.addEventListener('click',e=>{
    if(e.target!==d||(d.id==='crop'&&iBusy))return;
    const r=d.getBoundingClientRect();
    if(e.clientX<r.left||e.clientX>r.right||e.clientY<r.top||e.clientY>r.bottom)d.close();
  });
  click('zimg',()=>$('zoom').close());
  bindUpload();
  window.addEventListener('hashchange',route);
  for(const link of all('nav a'))link.addEventListener('click',()=>{
    if(link.hash==='#'+ui.tab)window.scrollTo(0,0);
  });
  document.addEventListener('visibilitychange',()=>{if(!document.hidden){poll();thumbStep()}});
  window.addEventListener('beforeunload',e=>{
    if(!iBusy&&!IMGS.length&&!Object.values(ui.dirty).some(Boolean))return;
    e.preventDefault();e.returnValue=true;
  });
}
function boot() {
  initTheme();
  click('scan',scan);
  on('wifiForm','submit',e=>{e.preventDefault();wifi()});
  click('showPass',togglePass);
  on('wifiDetails','toggle',()=>{
    if(!$('wifiDetails').open&&$('pw').type==='text')togglePass();
  });
  if(pairing){
    // No normal state polls, photo requests or upload handlers on the hotspot.
    document.title='墨屏 · 连接 Wi-Fi';
    document.body.classList.add('pairing');
    const brand=document.querySelector('.brand');
    brand.removeAttribute('href');
    $('wireless').prepend(element('h1','','连接 Wi-Fi'));
    $('pair').append(brand,$('wireless'));
    show('pair',true);show('pairIntro',true);
    $('wifiDetails').open=true;
    // A phone may reopen the captive tab when the radio changes channels.
    wifiBusy(true);
    wifiStatus(Date.now(),true);
    return;
  }
  buildControls();
  for(const el of all('.slow'))el.disabled=true;
  updateDraftButtons();
  bindAll();
  route();
  refLoad();
  poll();
  // Faster status while drawing; avoid full-speed polling in the background.
  setInterval(()=>{
    const delay=ui.offline?5000:inProgress()?950:2700;
    if(Date.now()-ui.requested>=delay)poll();
  },1000);
  setInterval(drawTimer,1000);
}
boot();
