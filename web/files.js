'use strict';
// 页面只保存当前目录的一页。版本来自设备，重启、外部改动或挂载变化时重新读取。
const files={
  path:'/',start:0,limit:24,stamp:'',ticket:0,timer:0,loading:false,
  changing:false,transferring:false,stop:false,xhr:null,editing:null
};
const fileBusy=()=>files.loading||files.changing||files.transferring;
const childPath=(path,n)=>(path==='/'?'':path)+'/'+n;
function fileLocks(){
  const busy=fileBusy();
  for(const id of ['cardUpload','newDir'])$(id).disabled=busy||!files.stamp;
  $('filesRefresh').disabled=busy;
  $('findFile').disabled=files.changing||files.transferring;
  $('fileRows').inert=busy;
  $('filePages').inert=busy;
}
function fileNote(message,error=false){
  text('fileNote',message);
  $('fileNote').classList.toggle('danger',error);
  show('fileNote',!!message);
}
function filesRoute(){
  ++files.ticket;clearTimeout(files.timer);
  files.loading=false;
  if(ui.tab==='files'&&!ui.offline)readFiles();
}
function crumbs(){
  const bar=$('crumbs');
  bar.replaceChildren();
  let path='';
  for(const part of files.path==='/'?['']:files.path.split('/')){
    if(part)path+='/'+part;
    const target=path||'/',label=part||'SD 卡';
    if(part)bar.append(element('span','muted','/'));
    if(target===files.path)bar.append(element('strong','',label));
    else bar.append(button(label,'link em',()=>goDir(target)));
  }
}
function goDir(path){
  if(files.changing||files.transferring)return;
  $('findFile').value='';files.start=0;files.path=path;
  readFiles();
}
function fileIcon(name){
  const holder=element('span','file-symbol');
  // 只接收本页内部的图标 ID。所有文件名均通过 textContent 显示。
  holder.innerHTML='<svg aria-hidden="true"><use href="#'+name+'"/></svg>';
  return holder;
}
function fileAction(label,icon,it,run){
  const b=button('','file-action '+(icon==='trash'?'danger':''),run);
  b.setAttribute('aria-label',label+' '+it.n);b.title=label;
  b.append(fileIcon(icon),element('span','file-action-label',label));
  return b;
}
function drawFile(it){
  const path=childPath(files.path,it.n);
  const row=element('div','file-line file-entry');
  row.setAttribute('role','listitem');
  const partial=it.lock==='partial',locked=it.lock==='private'||partial;
  const name=it.dir&&!locked?button('','file-name dir',()=>goDir(path)):element('div','file-name');
  const caption=element('span','file-caption');
  caption.append(element('span','file-text',it.n));
  const info=it.dir?'文件夹':size(it.s);
  caption.append(element('small','hint',info));
  name.title=it.n;
  name.append(fileIcon(it.dir?'folder':/\.bmp$/i.test(it.n)?'photo':'file'),caption);
  const actions=element('div','row file-actions');
  if(!it.dir&&!locked)actions.append(fileAction('下载','download',it,()=>transferFiles([it],true)));
  if(partial)actions.append(element('span','hint','未完成'),fileAction('清理','trash',it,()=>removeFile(it)));
  else if(it.lock)actions.append(element('span','hint',locked?'已保护':it.dir?'系统目录':'只读'));
  else actions.append(fileAction('改名','pencil',it,()=>nameFile(it)),fileAction('删除','trash',it,()=>removeFile(it)));
  row.append(name,element('span','muted entry-size',info),actions);
  $('fileRows').append(row);
}
async function readFiles(attempt=0) {
  if(ui.tab!=='files'||files.changing||files.transferring)return;
  const ticket=++files.ticket;
  clearTimeout(files.timer);
  const q=$('findFile').value.trim();
  const {path,start}=files;
  files.stamp='';files.loading=true;fileLocks();
  crumbs();$('fileRows').replaceChildren();text('fileCount','');show('filePages',false);
  fileNote('正在读取目录…');
  try{
    const d=await request('/api/files?path='+encode(path)+'&start='+start+'&q='+encode(q));
    if(ticket!==files.ticket)return;
    if(!d.stamp||d.path!==path||!Array.isArray(d.items)||!Number.isInteger(d.n)||d.n<0||
       !(d.limit>0)||d.items.length!==Math.max(0,Math.min(d.n-start,d.limit)))throw Error('目录数据不完整，请刷新');
    if(start&&start>=d.n){files.start=Math.max(0,Math.ceil(d.n/d.limit)-1)*d.limit;return readFiles()}
    files.limit=d.limit;
    d.items.sort((a,b)=>Number(b.dir)-Number(a.dir)||a.n.localeCompare(b.n,'zh-CN',{numeric:true}));
    for(const item of d.items)drawFile(item);
    files.stamp=d.stamp;
    text('fileCount',(q?'找到 ':'共 ')+d.n+' 项');
    show('filePages',d.n>d.limit);
    text('filePage',(1+start/d.limit)+' / '+Math.ceil(d.n/d.limit));
    $('filePrev').disabled=!start;
    $('fileNext').disabled=start+d.limit>=d.n;
    fileNote(d.n?'':q?'没有匹配的文件或文件夹':'空文件夹，可在这里新建目录或上传文件。');
  }catch(e){
    if(ticket!==files.ticket)return;
    if(e.status===503&&attempt<2){
      fileNote('SD 卡正忙，稍后重试…');
      files.timer=setTimeout(()=>{if(ticket===files.ticket)readFiles(attempt+1)},2500);
    }else fileNote('读取失败，'+e.message,true);
  }finally{
    if(ticket===files.ticket){files.loading=false;fileLocks()}
  }
}
function validFileName(n){
  if(!n||/^[ ]|[ .]$|[\x00-\x1f\x7f\\/:*?"<>|]/.test(n))return '请输入有效名称，不能包含路径分隔符、首尾空格或末尾的点';
  if(bytes(n)>255||bytes(childPath(files.path,n))>768)return '名称或完整路径过长';
  if(files.path.toLowerCase()==='/img'&&/\.bmp$/i.test(n)&&bytes(n)>63)return '图库文件名不能超过 63 字节';
  return '';
}
function nameFile(item=null){
  if(fileBusy()||!files.stamp)return;
  files.editing=item;
  files.editStamp=files.stamp;
  const field=$('fileName');
  text('fileTitle',item?'重命名':'新建文件夹');
  text('fileLabel',item?'新名称':'文件夹名称');
  text('fileError','');text('fileOK',item?'保存':'创建');
  field.value=item?.n||'';
  $('fileNameBox').showModal();field.focus();
  const end=item&&!item.dir?item.n.lastIndexOf('.'):-1;
  field.setSelectionRange?.(0,end>0?end:field.value.length);
}
async function removeFile(item){
  if(fileBusy()||!files.stamp)return;
  const stamp=files.stamp;
  if(!await ask(item.lock==='partial'?'清理未完成的上传？':item.dir?'删除文件夹？':'删除文件？','将永久删除“'+childPath(files.path,item.n)+'”。'+
    (item.dir?'只能删除空文件夹。':'此操作无法撤销。'),'确认删除',true))return;
  if(files.stamp===stamp)await changeFile('delete',item);
  else toast('目录有变化，请重新选择');
}
async function changeFile(op,item,name=''){
  if(fileBusy()||!files.stamp||ui.tab!=='files')return;
  const path=item?childPath(files.path,item.n):files.path;
  const editing=op!=='delete';
  files.changing=true;fileLocks();
  for(const b of $('fileNameBox').querySelectorAll('button'))b.disabled=true;
  let refresh=false,msg='';
  try{
    await request('/api/files/change',{method:'POST',headers:{'X-SD-Revision':files.stamp},
      body:new URLSearchParams({op,path,name})});
    if(files.path.toLowerCase()==='/img'&&item&&library.recent.delete(item.n)){
      if(name)library.recent.add(name);
      show('recent',!!library.recent.size);
    }
    changed();refresh=true;
    if(op==='mkdir'){files.start=0;$('findFile').value=''}
    msg=op==='delete'?'已删除':op==='rename'?'已改名':'文件夹已创建';
  }catch(e){
    if(e.status===412||e.status===404||!e.status){refresh=true;msg=e.status?'目录有变化，已重新读取':'操作结果未知，请检查目录'}
    else if(editing)text('fileError',e.message);
    else toast(e.message);
  }finally{
    for(const b of $('fileNameBox').querySelectorAll('button'))b.disabled=false;
    files.changing=false;fileLocks();
  }
  if(refresh){
    if(editing)$('fileNameBox').close();
    readFiles();
    toast(msg);
  }
}
function applyName(){
  if(files.editStamp!==files.stamp){
    $('fileNameBox').close();toast('目录有变化，请重新选择');return;
  }
  const name=$('fileName').value,it=files.editing;
  const error=validFileName(name);
  if(error){text('fileError',error);return}
  if(it?.n===name){$('fileNameBox').close();return}
  return changeFile(it?'rename':'mkdir',it,name);
}

// 浏览器以二进制请求原样收发。传输结束才显示成功，避免把已发完和已落盘混淆。
function transferOne(item,download) {
  const name=download?item.n:item.name;
  const path=encode(childPath(files.path,name));
  return new Promise((resolve,reject)=>{
    const xhr=files.xhr=new XMLHttpRequest();
    xhr.open(download?'GET':'POST',download?'/api/files/download?path='+path:'/api/files/upload');
    xhr.setRequestHeader('X-SD-Revision',files.stamp);
    if(download)xhr.responseType='blob';
    else{
      xhr.setRequestHeader('Content-Type','application/octet-stream');
      xhr.setRequestHeader('X-Path',path);
    }
    const target=download?xhr:xhr.upload;
    progress('transferBar',0);
    text('transferState','正在连接…');
    target.onprogress=e=>{
      const total=e.lengthComputable?e.total:download?item.s:item.size;
      progress('transferBar',total?e.loaded/total:0,!total);
      text('transferState',e.loaded===total&&!download?'正在写入 SD 卡…':size(e.loaded)+' / '+size(total));
    };
    xhr.onabort=()=>reject(Error('传输已取消'));
    xhr.ontimeout=()=>reject(Error('传输超时，请检查目录后重试'));
    xhr.onerror=()=>reject(Error('连接中断，请检查目录后重试'));
    xhr.onload=async()=>{
      try{
        const ok=xhr.status===200;
        if(!ok){
          const reason=download?await xhr.response.text():xhr.responseText;
          const error=Error(reason||'传输失败');
          error.status=xhr.status;
          throw error;
        }
        if(download){
          const blob=xhr.response;
          if(blob.size!==item.s)throw Error('文件大小有变化，请刷新后重新下载');
          const a=element('a');
          const url=URL.createObjectURL(blob);
          a.href=url;a.download=name;
          document.body.append(a);a.click();a.remove();
          setTimeout(()=>URL.revokeObjectURL(url),30000);
        }else{
          const {stamp}=JSON.parse(xhr.responseText);
          if(!stamp)throw Error('未收到保存确认，请检查目录');
          files.stamp=stamp;
        }
        resolve();
      }catch(e){reject(e)}
    };
    xhr.send(download?null:item);
  });
}
async function transferFiles(list,download=false){
  if(!list.length||fileBusy()||!files.stamp)return;
  files.stop=false;files.transferring=true;fileLocks();
  $('fileTransfer').showModal();
  let count=0,failure='',duplicates=0;
  try{
    for(const item of list){
      if(files.stop)break;
      const name=download?item.n:item.name;
      text('transferTitle',download?'正在下载':'正在上传 '+(count+duplicates+1)+' / '+list.length);
      text('transferName',name);
      try{
        const invalid=download?'':validFileName(name);
        if(invalid)throw Error(invalid);
        if(!download&&item.size>0x7fffffff)throw Error('单个文件需小于 2 GB');
        await transferOne(item,download);count++;
      }catch(e){
        if(!download&&e.status===409){duplicates++;continue}
        failure=name+' · '+e.message;break;
      }
    }
  }finally{
    files.xhr=null;files.transferring=false;
    $('fileTransfer').close();fileLocks();
  }
  if(!download&&count)changed();
  if(download&&!failure){toast('已交给浏览器下载');return}
  const result=(count?'已上传 '+count+' 个文件':'')+(duplicates?(count?'，':'')+'跳过 '+duplicates+' 个同名文件':'');
  if(!download&&count){files.start=0;$('findFile').value=''}
  await readFiles();
  if(failure)fileNote((result?result+'。':'')+failure,true);
  else toast(result||'传输已取消');
}
function bindFiles(){
  click('filesRefresh',()=>readFiles());
  click('newDir',()=>nameFile());
  click('fileOK',applyName);
  on('fileName','keydown',e=>{if(e.key==='Enter'&&!e.isComposing)applyName()});
  on('fileNameBox','cancel',e=>{if(files.changing)e.preventDefault()});
  on('fileTransfer','cancel',e=>e.preventDefault());
  click('fileStop',()=>{files.stop=true;files.xhr?.abort()});
  for(const [id,d] of [['filePrev',-1],['fileNext',1]])click(id,()=>{
    if(fileBusy()||$(id).disabled)return;
    files.start+=d*files.limit;readFiles();window.scrollTo(0,0);
  });
  on('findFile','input',()=>{
    ++files.ticket;clearTimeout(files.timer);files.start=0;files.loading=true;fileLocks();
    files.timer=setTimeout(()=>readFiles(),250);
  });
  click('cardUpload',()=>$('cardInput').click());
  on('cardInput','change',e=>{
    const selected=Array.from(e.target.files||[]);
    e.target.value='';transferFiles(selected);
  });
  const panel=$('filePanel');
  panel.addEventListener('dragover',e=>{e.preventDefault();if(!fileBusy())panel.classList.add('drop-active')});
  panel.addEventListener('dragleave',()=>panel.classList.remove('drop-active'));
  panel.addEventListener('drop',e=>{
    e.preventDefault();panel.classList.remove('drop-active');
    if(Array.from(e.dataTransfer?.items||[]).some(i=>i.webkitGetAsEntry?.()?.isDirectory)){
      toast('请先进入目标目录，再拖入文件');return;
    }
    transferFiles(Array.from(e.dataTransfer?.files||[]));
  });
}
