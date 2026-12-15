// Simulate the exact read-only endpoint contract without contacting a device.
import assert from 'node:assert/strict';
import {checkSD} from '../tools/check-sd.mjs';

const base = 'http://127.0.0.1/';
const items = Array.from({length:45}, (_,i) => ({n:i + ' #照片&.bmp',s:385078}));
function bitmap(step, corrupt) {
  const w = 800/step, h = 480/step, b = Buffer.alloc(1078+w*h);
  b.write('BM');
  for (const [at,value] of [[2,b.length],[10,1078],[18,w],[22,h]]) b.writeUInt32LE(value,at);
  b.writeUInt16LE(1,26);
  b.writeUInt16LE(8,28);
  for (let y=0;y<h;y++) for (let x=0;x<w;x++)
    b[1078+(h-1-y)*w+x] = (x+y)*step % 255;
  if (corrupt) b[1078+(h-1)*w] ^= 1;
  return b;
}
function mock(fault) {
  let retry = true, state = 0;
  return async (url,init) => {
    assert.equal(init.method,'GET');
    assert.equal(init.redirect,'error');
    assert.equal(url.origin+'/',base);
    const json = data => new Response(JSON.stringify(data));
    const query = url.searchParams;
    switch (url.pathname) {
      case '/api/state':
        return json({sdt:10000000000, up:100+state++, gver: fault==='remount' ? state : 1});
      case '/api/fs':
        return json({total:10000000000,used:17400000});
      case '/api/img': {
        const start = Number(query.get('start'));
        assert.equal(query.has('refresh'),start===0);
        if (fault==='busy') return new Response('',{status:202});
        const page = items.slice(start,start+40);
        if (fault==='duplicate' && start) page[0]=items[0];
        return json({items:page,n:items.length,used:items.length*385078,gver:1,
          next:start ? undefined : fault==='gap' ? 42 : 40});
      }
      case '/api/thumb': {
        assert(items.some(f=>f.n===query.get('name')));
        if (retry) { retry=false; return new Response('',{status:503}); }
        const large = query.has('large');
        return new Response(bitmap(large ? 2 : 5, large && fault==='pixel'));
      }
      default: assert.fail('unexpected endpoint');
    }
  };
}
const run = (fault,all=false) => checkSD(base,all,mock(fault),async()=>{});
const sample=await run();
assert.deepEqual([sample.photos,sample.pages,sample.checked,sample.retries],[45,2,3,1]);
assert.equal((await run(null,true)).checked,45);
await assert.rejects(run('busy'),/202/);
await assert.rejects(run('gap'),/分页/);
await assert.rejects(run('duplicate'),/重复/);
await assert.rejects(run('remount'),/检查期间/);
await assert.rejects(run('pixel'),/采样点/);
await assert.rejects(checkSD(base+'api/page?n=3',false,mock()),/首页/);
console.log('PASS: 只读 SD 检查、目录分页、忙状态、文件名编码、像素校验和设备重挂');
