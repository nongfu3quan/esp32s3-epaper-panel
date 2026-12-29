import {readFileSync} from 'node:fs';
import {execFileSync} from 'node:child_process';
import {createHash} from 'node:crypto';
import {inflateRawSync} from 'node:zlib';
import assert from 'node:assert/strict';

const hash = bytes => createHash('sha256').update(bytes).digest('hex');
const header = readFileSync('GDEY075Z08_Standalone/icons75.h','utf8');
const names = header.match(/iconNames\[\] = \{(.+?)\};/)[1];
const count = JSON.parse('['+names+']').length;
assert.equal(count, 19);
for (const [px, expected] of [
  [226,'61dd173f95bfdb84e09c980a6f789f36c7ffd9c85d9b928a0acd572a64ca707e'],
  [66, '338dbb8b7371647fda4acc6188b15d11909461984c4f09f32e3e93cacec024e4']
]) {
  const values = suffix => header.split('icon'+px+suffix+'[] PROGMEM = {')[1]
    .split('}')[0].trim().replace(/,$/,'').split(',').map(Number);
  const offsets = values('Offsets'), data = Buffer.from(values('Data'));
  assert.equal(offsets.length, count + 1);
  assert.equal(offsets[0], 0);
  assert.equal(offsets[count], data.length);
  assert.ok(data.length <= 65535);
  const raw = [Buffer.from(names+'\n')];
  for (let i=0; i<count; ++i) {
    const mask = inflateRawSync(data.subarray(offsets[i], offsets[i+1]));
    assert.equal(mask.length, px*Math.ceil(px/8));
    raw.push(mask);
  }
  assert.equal(hash(Buffer.concat(raw)), expected);
}
const dates = execFileSync('./.test/calendar.exe',{encoding:'utf8'}).trim().split(/\r?\n/);
assert.equal(dates.length, 4383);
const lunar = Buffer.alloc(8766), terms = Buffer.alloc(4383), festivals = Buffer.alloc(4383);
dates.forEach((line,i)=>{
  const [v,t,f] = line.split(',').map(Number);
  lunar.writeUInt16LE(v, 2*i);
  terms[i] = t;
  festivals[i] = f;
});
assert.equal(hash(lunar),'536ae58736884e4f8230e912c3cc8de28090976c4d6016d0e41d2b69bf6b5db4');
assert.equal(hash(terms),'0c00d76bc7a9f350597a1dfc20f0e999cfab838e6f69f3cafad64696e1cf7b1a');
assert.equal(hash(festivals),'944a0fbf1528774ca2459baa9af9f600a8997448cea8f9b7eb9d6a37de2c5f6a');
console.log('38 weather masks and 4,383 dates match the original assets.');
