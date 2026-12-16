// Read only the frame's public status, storage, directory and preview endpoints.
// Never save preview data, network settings or filenames to disk.
import {fileURLToPath} from 'node:url';
import {resolve} from 'node:path';
import {setTimeout as pause} from 'node:timers/promises';

function check(ok, message) {
  if (!ok) throw new Error(message);
}

function pixels(raw, w, h) {
  const b = Buffer.from(raw);
  check(b.length === 1078 + w*h && b.toString('ascii', 0, 2) === 'BM' &&
    b.readUInt32LE(2) === b.length && b.readUInt32LE(10) === 1078 &&
    b.readInt32LE(18) === w && b.readInt32LE(22) === h &&
    b.readUInt16LE(26) === 1 && b.readUInt16LE(28) === 8 && b.readUInt32LE(30) === 0,
    '预览图长度或 BMP 格式不符');
  return (x, y) => b[1078 + (h-1-y)*w + x];
}

export async function checkSD(address, all = false, request = fetch, wait = pause) {
  const base = new URL(address);
  check(base.protocol === 'http:' && !base.username && !base.password &&
        base.pathname === '/' && !base.search, '请用墨屏控制台首页的 HTTP 地址');
  let retries = 0;
  async function get(resource, params = {}, binary = false) {
    const url = new URL('/api/' + resource, base);
    url.search = new URLSearchParams(params);
    for (let attempt = 0; ; ++attempt) {
      const r = await request(url, {method:'GET', redirect:'error', signal:AbortSignal.timeout(15000)});
      if (r.status === 200) return binary ? r.arrayBuffer() : r.json();
      await r.body?.cancel();
      if ((r.status !== 202 && r.status !== 503) || attempt >= 2)
        throw new Error('/api/' + resource + ' 返回 HTTP ' + r.status);
      ++retries;
      await wait(1000 * (attempt+1));
    }
  }
  const start = await get('state');
  const fs = await get('fs');
  check(Number.isSafeInteger(fs.total) && fs.total > 0 && Number.isSafeInteger(fs.used) &&
    fs.used >= 0 && fs.used <= fs.total, '存储容量查询异常');
  const items = [], names = new Set();
  let bytes = 0, pages = 0, first;
  for (;;) {
    const page = await get('img', pages ? {start:items.length} : {start:0, refresh:1});
    ++pages;
    if (!first) first = page;
    check(Array.isArray(page.items) && page.n === first.n && page.used === first.used &&
      page.gver === start.gver && Number.isSafeInteger(page.gver),
      '目录发生变化，请等上传、删除或重新挂载结束后复查');
    for (const file of page.items) {
      check(typeof file.n === 'string' && file.n.length && !names.has(file.n) &&
        Number.isSafeInteger(file.s) && file.s >= 0, '图库有重复项或文件大小异常');
      items.push(file);
      names.add(file.n);
      bytes += file.s;
    }
    if (page.next == null) break;
    check(page.items.length && page.next === items.length && items.length < page.n, '图库分页不连续');
  }
  check(items.length === first.n && bytes === first.used, '图库数量或字节数不符');
  const sample = all || items.length <= 3 ? items : [items[0], items[Math.floor(items.length/2)], items.at(-1)];
  const times = [];
  for (const {n:name} of sample) {
    const small = pixels(await get('thumb', {name}, true), 160, 96);
    const then = performance.now();
    const large = pixels(await get('thumb', {name, large:1}, true), 400, 240);
    times.push(Math.round(performance.now() - then));
    // 160×96 and 400×240 are sampled from the same 800×480 image.
    for (let y=0; y<48; ++y) for (let x=0; x<80; ++x)
      check(small(x*2,y*2) === large(x*5,y*5), '同一照片的两种预览采样点不一致');
  }
  const end = await get('state');
  check(end.up >= start.up && end.gver === start.gver, '检查期间设备重启或图库发生变化');
  check(end.sdt === fs.total, '概览与存储页报告的容量不一致');
  times.sort((a,b) => a-b);
  const m = Math.floor(times.length / 2);
  return {photos:items.length, pages, bytes, total:fs.total, used:fs.used,
    checked:sample.length, retries,
    medianMs: times.length ? (times[m] + times[Math.floor((times.length-1)/2)])/2 : null,
    maxMs: times.at(-1) ?? null};
}

if (process.argv[1] && resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const [address, option, ...other] = process.argv.slice(2);
  if (!address || (option && option !== '--all') || other.length) {
    console.error('用法  node tools/check-sd.mjs http://设备地址/ [--all]');
    process.exitCode = 2;
  } else {
    try {
      const r = await checkSD(address, option === '--all');
      console.log('图库共 %d 张，%d 页，%d 字节。SD 卡已用 %d / %d 字节。', r.photos, r.pages, r.bytes, r.used, r.total);
      console.log('检查 %d 对预览，忙状态重试 %d 次。', r.checked, r.retries);
      if (r.checked) console.log('大图响应中位数 %d ms，最长 %d ms，包含重试等待。', r.medianMs, r.maxMs);
    } catch (e) {
      console.error('检查未完成，' + e.message);
      process.exitCode = 1;
    }
  }
}
