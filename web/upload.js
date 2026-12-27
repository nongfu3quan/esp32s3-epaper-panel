'use strict';
// 上传：本机裁切、灰度、打包成 800×480 的 8 位 BMP，设备只收成品。
// 档位曲线与逐行校准表由设备下发，灰阶预览只改变显示，不改上传的 BMP。
let REF=null,SHDW=1.2,MODE=0,ROW_LUT=null,IMGS=[],iBusy=false;
const neutralTone={brightness:0,contrast:0,shadows:0,highlights:0,sharpness:0};
let cropItem=null,cropK=1,cropX=0,cropY=0,cropTone=null;
let cropBase=null,cropView='after',cropFrame=0;
const wait=ms=>new Promise(resolve=>setTimeout(resolve,ms));
const pad2=n=>String(n).padStart(2,'0');
const slug=s=>s.replace(/\.[^.]+$/,'').replace(/[^A-Za-z0-9_-]/g,'').substring(0,20)||'img';

function refLoad() {
  request('/api/ref').then(o=>{
    if(!o?.ref||o.ref.length<2)return;
    REF=o.ref;if(o.shadow)SHDW=o.shadow;MODE=o.mode!=null?+o.mode:(o.pm?1:0);
    ROW_LUT=buildRowLut(o);
    for(const it of IMGS)if(it.g)it.pv=iPrev(it);
    if(cropItem)previewCrop();
    renderQueue();
  }).catch(()=>{});
}
// 用与 imgRowMap 相同的单精度插值，阈值相等时取较暗档。
function buildRowLut(o) {
  const n=o.ref.length,hex=o.bands;
  if(!hex||hex.length!==24*n*2||!(/^[0-9a-f]+$/i.test(hex))||
     o.gray?.length!==n||!(o.white>o.black))return null;
  const bands=Uint8Array.from(hex.match(/../g),v=>parseInt(v,16));
  const lut=new Uint8Array(480*256),thr=new Float32Array(n-1);
  const f=Math.fround,scale=f(255/(o.white-o.black));
  for(let y=0;y<480;y++){
    const p=Math.max(0,Math.min(23,f((y-9)/20))),j=Math.floor(p),fr=f(p-j);
    const a=j*n,b=Math.min(j+1,23)*n;
    const at=k=>f(f(bands[a+k]*f(1-fr))+f(bands[b+k]*fr));
    for(let k=0;k<n-1;k++)thr[k]=f(f(f(at(k)+at(k+1))*0.5-o.black)*scale);
    for(let v=0,k=0;v<256;v++){
      while(k<n-1&&v>thr[k])k++;
      lut[y*256+v]=o.gray[k];
    }
  }
  return lut;
}
// 旧固件没有 bands，保留原来的整屏表。
function iLut() {
  if(!REF)return null;
  const n=REF.length-1,cut=[],lut=new Uint8Array(256);
  for(let i=0;i<n;i++)cut.push((REF[i]+REF[i+1])/2);
  for(let v=0;v<256;v++) {
    let L=v/255;
    if(SHDW>1&&L<0.5)L=0.5*Math.pow(L/0.5,SHDW);
    if(MODE===1)L=REF[0]+(REF[n]-REF[0])*L;   // 与固件 IMG_MAP_MODE==1 同一口径；模式 2 的边界在 ref 表里
    let lv=0;
    for(let i=0;i<n;i++)if(L>=cut[i])lv=i+1;
    lut[v]=Math.round(REF[lv]*255);
  }
  return lut;
}
function applyGray(g,d) {
  const lut=ROW_LUT||iLut();
  for(let y=0,i=0;y<480;y++){
    const offset=ROW_LUT?y*256:0;
    for(let x=0;x<800;x++,i++){
      const v=lut?lut[offset+g[i]]:g[i];
      d[i*4]=d[i*4+1]=d[i*4+2]=v;d[i*4+3]=255;
    }
  }
}
// 初始裁切：短边铺满 800×480，按锚点决定多余的那一边靠哪
function iFit(it) {
  const k=Math.max(800/it.bm.width,480/it.bm.height);
  it.ck=k;
  it.cx=(800-it.bm.width*k)/2;
  it.cy=(480-it.bm.height*k)*(it.ay==null?it.a:it.ay);
}
function iCrop(it,k=it.ck,cx=it.cx,cy=it.cy) {
  const c=document.createElement('canvas');c.width=800;c.height=480;
  const x=c.getContext('2d',{willReadFrequently:true});
  x.fillStyle='#fff';x.fillRect(0,0,800,480);
  const w=it.bm.width*k,h=it.bm.height*k;
  x.drawImage(it.bm,cx,cy,w,h);
  const image=x.getImageData(0,0,800,480),d=image.data,g=new Uint8Array(384000);
  for(let i=0,v=0;i<d.length;i+=4)g[v++]=(d[i]*30+d[i+1]*59+d[i+2]*11)/100|0;
  return {image,g,left:Math.max(0,Math.round(cx)),right:Math.min(800,Math.round(cx+w)),
    top:Math.max(0,Math.round(cy)),bottom:Math.min(480,Math.round(cy+h))};
}
// 在未量化的灰度上处理。只改照片覆盖的区域，整图模式的留白始终为白色。
function tuneGray({g,left,right,top,bottom},tone) {
  if(!Object.values(tone).some(Boolean))return g;
  const {brightness,contrast,shadows,highlights,sharpness}=tone;
  const gain=1+contrast/(contrast<0?100:50);
  const lut=new Uint8ClampedArray(256);
  for(let i=0;i<256;i++) {
    // 两段曲线各调半个色域，锚定黑、白和中灰，极限值也不反转明暗。
    const u=(i%128)/127;
    const v=i+1.2*(i<128?shadows:highlights)*u*(1-u);
    lut[i]=(v-127.5)*gain+127.5+brightness;
  }
  const out=new Uint8Array(g);
  for(let y=top;y<bottom;y++)
    for(let i=y*800+left,end=y*800+right;i<end;i++)out[i]=lut[g[i]];
  if(!sharpness)return out;
  // 锐化只读取上一阶段的像素，不跨行、不过图像边缘。
  const sharp=new Uint8ClampedArray(out),strength=sharpness/200;
  for(let y=top+1;y<bottom-1;y++){
    for(let i=y*800+left+1,end=y*800+right-1;i<end;i++)
      sharp[i]=out[i]+strength*(4*out[i]-out[i-1]-out[i+1]-out[i-800]-out[i+800]);
  }
  return new Uint8Array(sharp.buffer);
}
function iPrev(cv) {
  const c=document.createElement('canvas');c.width=800;c.height=480;
  const x=c.getContext('2d'),im=x.createImageData(800,480),d=im.data;
  applyGray(cv.g,d);
  x.putImageData(im,0,0);
  const s=document.createElement('canvas');s.width=200;s.height=120;
  s.getContext('2d').drawImage(c,0,0,200,120);
  return s.toDataURL('image/png');
}
// 1078 字节头 + 800×480 索引色，行序自下而上，与固件 imgLoad 一致
function iBmp(g) {
  const size=1078+384000,b=new Uint8Array(size);
  let o=0;
  const u8=v=>{b[o++]=v&255};
  const u16=v=>{b[o++]=v&255;b[o++]=(v>>8)&255};
  const u32=v=>{b[o++]=v&255;b[o++]=(v>>8)&255;b[o++]=(v>>16)&255;b[o++]=(v>>24)&255};
  u8(66);u8(77);u32(size);u16(0);u16(0);u32(1078);
  u32(40);u32(800);u32(480);u16(1);u16(8);u32(0);u32(384000);u32(2835);u32(2835);u32(256);u32(256);
  for(let i=0;i<256;i++){b[o++]=i;b[o++]=i;b[o++]=i;b[o++]=0}
  for(let y=479;y>=0;y--){const r=y*800;for(let x=0;x<800;x++)b[o++]=g[r+x]}
  return b;
}
function freeItem(it) {
  it.bm?.close?.();
  it.bm=null;
}
function updateItem(it,source=iCrop(it)) {
  it.g=tuneGray(source,it.tone);it.pv=iPrev(it);it.ok=0;it.error='';
}
function renderQueue() {
  const box=$('ilist');
  box.replaceChildren();
  IMGS.forEach((it,i)=>{
    const row=element('div','queueItem');
    if(it.pv) {
      const preview=button('','thumbEdit',()=>iEdit(i));
      preview.setAttribute('aria-label','编辑 '+it.name);
      preview.disabled=iBusy;
      const im=element('img');im.src=it.pv;im.alt='';
      preview.append(im);row.append(preview);
    } else row.append(element('span','blank'));
    const info=element('div'),title=element('div','ell',pad2(i+1)+'. '+it.name);
    title.title=it.name;
    const ready=Object.values(it.tone).some(Boolean)?'已调节 · 376 KB':'待上传 · 376 KB';
    const label=it.ok?'已上传':it.error||(!it.g?'正在解码…':REF?ready:'等待灰阶参数');
    info.append(title,element('div',it.error?'hint error':'hint',label));
    const tools=element('div','row');
    const edit=button('编辑','link em',()=>iEdit(i)),remove=button('移除','link',()=>iDrop(i));
    edit.disabled=iBusy||!it.g||!!it.editing;
    remove.disabled=iBusy;
    tools.append(edit,remove);info.append(tools);row.append(info);box.append(row);
  });
  if(!IMGS.length)box.append(element('p','hint','还没有选照片'));
  text('icnt',IMGS.length+' 张');
  updateUploadEntry();
  updateUploadControls();
  $('clearQueue').disabled=!IMGS.length||iBusy;
  $('hideUpload').disabled=$('choose').disabled=iBusy;
  show('clearQueue',!iBusy);show('stopUpload',iBusy);
  text('uploadAll',iBusy?'正在上传…':IMGS.some(it=>it.error)?'重试上传':IMGS.length===1?'仅上传':'开始上传');
}
function updateUploadControls() {
  const locked=!IMGS.length||iBusy||ui.offline||IMGS.some(it=>!it.g||it.editing);
  $('uploadAll').disabled=locked;
  show('uploadAndShow',IMGS.length===1&&!iBusy);
  $('uploadAndShow').disabled=locked||inProgress();
}
function updateUploadEntry() {
  const expanded=!$('uploadBox').hidden;
  $('uploadBox').classList.toggle('has-files',!!IMGS.length);
  text('uploadLabel',expanded?'添加照片':'上传照片');
  show('resumeQueue',IMGS.length&&!expanded);
  text('queueSummary','还有 '+IMGS.length+' 张待上传');
  $('navGallery').classList.toggle('dirty',!!IMGS.length);
  $('navGallery').setAttribute('aria-label',IMGS.length?'图库，'+IMGS.length+' 张待上传':'图库');
}
function iDrop(i) {
  if(iBusy||i<0||i>=IMGS.length)return;
  freeItem(IMGS[i]);IMGS.splice(i,1);renderQueue();
  if(!IMGS.length){show('uploadMeter',false);text('ilab','选择照片后可逐张编辑，再上传。')}
}
function iClear() {
  if(iBusy)return;
  for(const it of IMGS)freeItem(it);
  IMGS=[];renderQueue();show('uploadMeter',false);text('ilab','上传队列已清空');
}
// Decode one full-size photo at a time. Retain only the File, screen-size
// grayscale data and a small preview, reopening the File for manual cropping.
let decodeQueue=Promise.resolve();
async function decodeFile(file) {
  if(typeof createImageBitmap==='function') {
    try {return await createImageBitmap(file)}catch{}
  }
  const url=URL.createObjectURL(file),img=new Image();
  try {
    img.src=url;await img.decode();
    return img;
  } finally {URL.revokeObjectURL(url)}
}
function addFiles(files,anchor) {
  if(iBusy||cropItem)return;
  const list=Array.from(files||[]);
  if(!list.length)return;
  show('uploadMeter',false);
  for(const file of list){
    const it={file,name:file.name||'photo',a:anchor,ok:0,tone:{...neutralTone}};
    IMGS.push(it);
    decodeQueue=decodeQueue.then(async()=>{
      if(!IMGS.includes(it))return;
      try {
        it.bm=await decodeFile(file);
        if(!IMGS.includes(it))return;
        iFit(it);updateItem(it);
      } catch {
        iDrop(IMGS.indexOf(it));toast('无法读取照片 '+it.name);
      } finally {
        freeItem(it);renderQueue();
      }
    });
  }
  renderQueue();
  text('ilab','点「编辑」裁切或调节明暗。重名时自动改名，原照片会保留。');
}
// 只在构图变化时重新采样。调节、对比和应用都从同一份未处理像素开始。
function previewCrop() {
  if(cropFrame||!cropItem)return;
  cropFrame=requestAnimationFrame(()=>{
    cropFrame=0;
    if(!cropItem)return;
    if(!cropBase)cropBase=iCrop(cropItem,cropK,cropX,cropY);
    const x=$('cvc').getContext('2d');
    if(cropView==='color')x.putImageData(cropBase.image,0,0);
    else {
      const g=cropView==='before'?cropBase.g:tuneGray(cropBase,cropTone);
      if(!cropBase.preview)cropBase.preview=x.createImageData(800,480);
      applyGray(g,cropBase.preview.data);
      x.putImageData(cropBase.preview,0,0);
    }
    text('cropStatus',cropView==='color'?(cropItem.tag?'卡上原图':'彩色原图'):REF?'墨屏灰阶预览':'普通灰度 · 等待屏幕参数');
  });
}
function setCropView(view) {
  cropView=view;
  for(const b of all('[data-view]'))pressed(b,b.dataset.view===view);
  previewCrop();
}
function showToneValue(id,v) {
  const slider=$(id);
  slider.style.setProperty('--pos',100*(v-slider.min)/(slider.max-slider.min)+'%');
  text(id+'Val',v>0?'+'+v:String(v));
}
function showTone(tone) {
  cropTone={...tone};
  for(const [id,v] of Object.entries(cropTone)){
    $(id).value=v;
    showToneValue(id,v);
  }
  setCropView('after');
}
function cdraw() {
  const item=cropItem;
  if(!item)return;
  cropBase=null;
  previewCrop();
  const base=Math.max(800/item.bm.width,480/item.bm.height);
  text('czoomv',(cropK/base).toFixed(2)+'×');
}
function openEditor(it) {
  const stored=!!it.tag;
  cropItem=it;
  cropK=it.ck;cropX=it.cx;cropY=it.cy;
  text('cropname',it.name);
  $('crop').classList.toggle('stored',stored);
  show('cropCopy',stored);
  text('cropOK',stored?'保存修改':'应用调整');
  showTone(it.tone);
  $('crop').showModal();cdraw();
}
async function iEdit(i) {
  const it=IMGS[i];
  if(iBusy||cropItem||!it?.g||it.editing)return;
  it.editing=true;
  try {
    const bm=await decodeFile(it.file);
    if(!IMGS.includes(it)||cropItem||ui.tab!=='gallery'||$('uploadBox').hidden){bm.close?.();return}
    it.bm=bm;openEditor(it);
  }catch(e){toast('无法打开照片，请重新选择')}
  finally{it.editing=false;renderQueue()}
}
function czoomAt(f,mx,my) {
  const item=cropItem;
  if(!item)return;
  const base=Math.max(800/item.bm.width,480/item.bm.height);
  const k2=Math.min(base*12,Math.max(base*0.12,cropK*f));
  if(k2===cropK){cdraw();return}
  cropX=mx-(mx-cropX)*(k2/cropK);
  cropY=my-(my-cropY)*(k2/cropK);
  cropK=k2;cdraw();
}
const czoom=f=>czoomAt(f,400,240);
function cfit(mode) {
  const item=cropItem;
  if(!item)return;
  const k=mode==='fill'?Math.max(800/item.bm.width,480/item.bm.height)
    :Math.min(800/item.bm.width,480/item.bm.height);
  cropK=k;
  cropX=(800-item.bm.width*k)/2;
  cropY=(480-item.bm.height*k)/2;
  cdraw();
}
function creset() {
  const item=cropItem;
  if(!item)return;
  const initial={...item};
  iFit(initial);cropK=initial.ck;cropX=initial.cx;cropY=initial.cy;cdraw();
}
function cok() {
  const item=cropItem;
  if(!item)return;
  if(item.tag)return saveStoredPhoto(false);
  item.ck=cropK;item.cx=cropX;item.cy=cropY;item.tone=cropTone;
  updateItem(item,cropBase||iCrop(item));
  renderQueue();
  $('crop').close();
  toast('调整已应用');
}
function savingPhoto(busy,copy) {
  iBusy=busy;
  $('editFields').inert=busy;
  for(const id of ['cropClose','cropCancel','cropCopy','cropOK'])$(id).disabled=busy;
  text('cropCopy',busy&&copy?'保存中…':'另存副本');
  text('cropOK',busy&&!copy?'保存中…':'保存修改');
}
async function saveStoredPhoto(copy) {
  const item=cropItem;
  if(!item?.tag||iBusy)return;
  if(ui.offline){toast('设备未连接');return}
  if(!copy){
    if(cropK===1&&cropX===0&&cropY===0&&!Object.values(cropTone).some(Boolean)){
      toast('尚未调整照片');return;
    }
    if(!await ask('覆盖卡上的照片？','将用调整后的 800 × 480 灰阶图替换“'+item.name+'”。此操作无法撤销。想保留原图，请取消后选「另存副本」。','确认覆盖',true))return;
    if(item!==cropItem||!$('crop').open)return;
  }
  savingPhoto(true,copy);
  let saved='';
  try {
    const source=cropBase||iCrop(item,cropK,cropX,cropY);
    const g=tuneGray(source,cropTone);
    if(copy) {
      const job={name:item.name,g};
      const taken=new Set(library.items.map(it=>it.n.toLowerCase()));
      stopRequested=false;
      await putItem(job,0,taken,copyStem(item.name));
      if(!job.ok){toast(job.error||'未能保存副本');return}
      saved=job.target;
    } else {
      await request('/api/photo',{method:'POST',message:true,headers:{
        'Content-Type':'application/octet-stream','X-Name':encode(item.name),'If-Match':item.tag
      },body:new Blob([iBmp(g)],{type:'application/octet-stream'})},45000);
      saved=item.name;
    }
  } catch(e) {
    const errors={404:'原图已删除，可另存副本',412:'原图已被修改，请另存副本或重新打开',422:'原图已不可用，请另存副本'};
    toast(errors[e.status]||(e.status?e.message:'保存结果未知，请刷新图库确认'));
  } finally {savingPhoto(false,copy)}
  if(saved){
    if(cropItem===item)$('crop').close();
    await savedPhoto(saved,copy);
  }
}
// X-Create-Only also covers two clients adding the same file concurrently.
// The ESP32 sanitizes the ASCII stem at 28 bytes, so reserve room for a suffix.
function copyStem(name) {
  return (slug(name).replace(/[-_]+$/,'')||'img')+'_edit';
}
function freeName(stem,taken) {
  let index=1;
  for(;;) {
    const suffix=index===1?'':'_'+index;
    const name=stem.slice(0,28-suffix.length)+suffix+'.bmp';
    if(!taken.has(name.toLowerCase()))return name;
    index++;
  }
}
let stopRequested=false,castUpload=false;
async function putItem(it,index,taken,stem=pad2(index+1)+'_'+slug(it.name)) {
  const body=new Blob([iBmp(it.g)],{type:'application/octet-stream'});
  let conflicts=0,retries=0;
  while(!stopRequested){
    const name=freeName(stem,taken);
    try {
      await request('/api/put',{method:'POST',message:true,headers:{
        'Content-Type':'application/octet-stream','X-Name':name,'X-Create-Only':'1'
      },body},45000);
      taken.add(name.toLowerCase());it.ok=1;it.target=name;
      return;
    } catch(e) {
      if(e.status===409&&conflicts++<8) {
        taken.add(name.toLowerCase());continue;
      }
      if(e.status===503&&retries++<3) {
        if(cropItem?.tag)toast('设备正忙，3 秒后重试');
        else text('ilab','设备正忙，3 秒后重试 '+it.name);
        await wait(3000);continue;
      }
      // A timeout can occur after the file was written. Avoid a second
      // automatic POST when the outcome of the original request is unknown.
      it.error=e.status?e.message:'无法确认上传结果，请先检查图库';
      return;
    }
  }
}
async function uploadAll(display=false) {
  if(iBusy||!IMGS.length||IMGS.some(it=>!it.g||it.editing))return;
  if(!REF){toast('正在读取灰阶参数，请稍后重试');refLoad();return}
  if(ui.offline){toast('设备未连接');return}
  if(display&&(IMGS.length!==1||!canStart()))return;
  castUpload=display;
  iBusy=true;stopRequested=false;renderQueue();drawTimer();
  $('stopUpload').disabled=false;
  const total=IMGS.length,taken=new Set(library.items.map(it=>it.n.toLowerCase()));
  show('uploadMeter',true);progress('uploadMeter',0);
  try {
    for(let i=0;i<total&&!stopRequested;i++){
      const it=IMGS[i];
      it.error='';
      text('ilab','正在上传 '+(i+1)+' / '+total+' · '+it.name);
      await putItem(it,i,taken);
      progress('uploadMeter',(i+1)/total);renderQueue();
    }
  } finally {
    const ok=IMGS.filter(it=>it.ok);
    const chosen=castUpload&&!stopRequested&&ok.length===1?ok[0].target:'';
    castUpload=false;
    IMGS=IMGS.filter(it=>!it.ok);
    iBusy=false;
    const message='已上传 '+ok.length+' / '+total+' 张'+(IMGS.length?'，剩余 '+IMGS.length+' 张保留在队列中':'');
    text('ilab',message);toast(message);
    renderQueue();drawTimer();
    if(ok.length){
      for(const it of ok)library.recent.add(it.target);
      show('recent',true);
    }
    if(!IMGS.length&&ok.length) {
      show('uploadBox',false);updateUploadEntry();
      $('search').value='';library.filter='recent';
      for(const b of all('[data-filter]'))pressed(b,b.dataset.filter==='recent');
      if(ui.tab==='gallery')window.scrollTo(0,0);
    }
    if(chosen&&ui.tab==='gallery'){
      // Only issue the display command after a confirmed write. Use the
      // actual SD name, including the suffix assigned on a conflict.
      if(await runScreen('/api/page?n=8&img='+encode(chosen),'正在显示新照片')){
        resetGallery();
        poll();
        return;
      }
      toast('照片已上传，暂未上屏，可在图库重新选择');
    }
    if(activeGallery())imgLs(0,true);
    else resetGallery();
    poll();
  }
}
function openUpload() {
  if(ui.tab!=='gallery')navigate('gallery');
  show('uploadBox',true);
  updateUploadEntry();
  if(!REF)refLoad();
  window.scrollTo(0,0);
}
function bindUpload() {
  for(const b of all('[data-upload]'))b.addEventListener('click',()=>{
    if(iBusy){toast('请等待上传完成');return}
    const adding=ui.tab==='gallery'&&!$('uploadBox').hidden;
    openUpload();
    if(adding||!IMGS.length)$('ifile').click();
  });
  click('resumeQueue',openUpload);
  on('choose','click',()=>$('ifile').click());
  on('ifile','change',e=>{
    if(iBusy){toast('请等待上传完成');e.target.value='';return}
    addFiles(e.target.files,Number($('ianch').value));
    e.target.value='';
  });
  on('hideUpload','click',()=>{if(!iBusy){show('uploadBox',false);updateUploadEntry()}});
  click('uploadAll',()=>uploadAll());
  click('uploadAndShow',()=>uploadAll(true));
  click('stopUpload',()=>{
    stopRequested=true;$('stopUpload').disabled=true;
    text('ilab','当前照片处理完后停止');
  });
  for(const b of all('[data-view]'))b.addEventListener('click',()=>setCropView(b.dataset.view));
  for(const id of Object.keys(neutralTone))on(id,'input',()=>{
    const v=cropTone[id]=Number($(id).value);
    showToneValue(id,v);
    setCropView('after');
  });
  click('resetTone',()=>showTone(neutralTone));
  click('clearQueue',iClear);
  click('less',()=>czoom(1/1.2));
  click('more',()=>czoom(1.2));
  click('fill',()=>cfit('fill'));
  click('whole',()=>cfit('whole'));
  click('resetCrop',creset);
  click('cropOK',cok);
  click('cropCopy',()=>saveStoredPhoto(true));
  on('crop','cancel',e=>{if(iBusy)e.preventDefault()});
  const gallery=$('pane-gallery');
  const receive=files=>{
    if(iBusy){toast('请等待上传完成');return}
    const images=Array.from(files||[]).filter(f=>f.type.startsWith('image/')||/\.(jpe?g|webp|png|gif|bmp|avif)$/i.test(f.name));
    if(!images.length){toast('请添加图片文件');return}
    openUpload();addFiles(images,Number($('ianch').value));
  };
  gallery.addEventListener('dragover',e=>{
    if(!e.dataTransfer?.types.includes('Files'))return;
    e.preventDefault();
    if(!iBusy)gallery.classList.add('dragging');
  });
  gallery.addEventListener('dragleave',e=>{
    if(!gallery.contains(e.relatedTarget))gallery.classList.remove('dragging');
  });
  gallery.addEventListener('drop',e=>{
    e.preventDefault();gallery.classList.remove('dragging');
    receive(e.dataTransfer?.files);
  });
  document.addEventListener('paste',e=>{
    if(ui.tab!=='gallery'||all('dialog[open]').length||!e.clipboardData?.files?.length)return;
    e.preventDefault();receive(e.clipboardData.files);
  });
  const cv=$('cvc');
  // Capture each touch separately so lifting one finger resumes panning
  // from the current position, without a jump.
  const touches=new Map();
  function point(e){
    const r=cv.getBoundingClientRect();
    return {x:(e.clientX-r.left)*800/r.width,y:(e.clientY-r.top)*480/r.height};
  }
  function gesture(){
    const [a,b]=touches.values();
    if(!b)return a;
    return {x:(a.x+b.x)/2,y:(a.y+b.y)/2,d:Math.max(1,Math.hypot(a.x-b.x,a.y-b.y))};
  }
  cv.addEventListener('pointerdown',e=>{
    if(!cropItem||touches.size>=2)return;
    touches.set(e.pointerId,point(e));
    try{cv.setPointerCapture(e.pointerId)}catch{}
  });
  cv.addEventListener('pointermove',e=>{
    if(!touches.has(e.pointerId)||!cropItem)return;
    const old=gesture();
    touches.set(e.pointerId,point(e));
    const cur=gesture();
    cropX+=cur.x-old.x;cropY+=cur.y-old.y;
    if(cur.d)czoomAt(cur.d/old.d,cur.x,cur.y);
    else cdraw();
  });
  for(const type of ['pointerup','pointercancel','lostpointercapture'])
    cv.addEventListener(type,e=>touches.delete(e.pointerId));
  cv.addEventListener('wheel',e=>{
    if(!cropItem)return;
    e.preventDefault();
    const r=cv.getBoundingClientRect();
    czoomAt(e.deltaY<0?1.15:1/1.15,(e.clientX-r.left)*800/Math.max(1,r.width),(e.clientY-r.top)*480/Math.max(1,r.height));
  },{passive:false});
  cv.addEventListener('keydown',e=>{
    if(!cropItem)return;
    const step=e.shiftKey?40:12;
    if(e.key==='ArrowLeft')cropX+=step;
    else if(e.key==='ArrowRight')cropX-=step;
    else if(e.key==='ArrowUp')cropY+=step;
    else if(e.key==='ArrowDown')cropY-=step;
    else return;
    e.preventDefault();cdraw();
  });
  $('crop').addEventListener('close',()=>{
    if(cropFrame)cancelAnimationFrame(cropFrame);
    cropFrame=0;cropBase=null;cropTone=null;
    if(cropItem)freeItem(cropItem);
    cropItem=null;touches.clear();thumbStep();
  });
  renderQueue();
}
