import test from 'node:test'
import assert from 'node:assert/strict'
import { spawnSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'
import { join } from 'node:path'
import fs from 'node:fs'
import { tmpdir } from 'node:os'
import { createHash } from 'node:crypto'
import vm from 'node:vm'
import { deliver } from '../scripts/deliver.mjs'

const cli = fileURLToPath(new URL('../scripts/baipeng.mjs', import.meta.url))
const hash = (path) => createHash('sha256').update(fs.readFileSync(path)).digest('hex')
function temp(t) {
  const folder = fs.mkdtempSync(join(tmpdir(), 'baipeng-test-'))
  t.after(() => fs.rmSync(folder, { force: true, recursive: true }))
  return folder
}
function invoke(args, ok = true) {
  const r = spawnSync(process.execPath, [cli, ...args], { encoding: 'utf8' })
  assert.equal(r.status, ok ? 0 : 1, r.stderr + r.stdout)
  return r.stdout + r.stderr
}
function make(path, payload) {
  fs.writeFileSync(path, payload)
  return { path, sha: hash(path) }
}

// These are deliberately inert byte fixtures. The image engine is never run.
test('明确清单、同名配对、已有目录与重复编号保护', (t) => {
  const folder = temp(t),
    list = join(folder, 'list.tsv'),
    job = join(folder, 'P 图后', 'v1')
  const raw = make(join(folder, '照片 01.CR2'), 'RAW fixture')
  make(join(folder, '照片 01.JPG'), 'existing')
  make(list, '照片 01.CR2\t-0.12\n')
  invoke(['init', job, 'face', list, folder])
  const frame = JSON.parse(fs.readFileSync(join(job, 'job.json'))).frames[0]
  assert.ok(frame.base.path.endsWith('照片 01.JPG'))
  assert.equal(frame.ev, -0.12)
  assert.match(invoke(['init', job, 'face', list, folder], false), /已存在/)
  make(list, '照片 01.CR2\n照片 01.CR2\n')
  assert.match(invoke(['init', join(folder, 'duplicate'), 'full', list], false), /冲突/)
  make(list, '照片 01.JPG\n')
  assert.match(invoke(['init', join(folder, 'jpeg'), 'full', list], false), /RAW/)
  assert.equal(hash(raw.path), raw.sha)
})
test('拦截重复背景、未完成打包、错误参数和篡改', (t) => {
  const folder = temp(t),
    job = join(folder, 'run')
  const list = make(join(folder, 'list.tsv'), 'A.NEF\nB.NEF\n')
  for (const id of ['A', 'B']) make(join(folder, id + '.NEF'), id)
  invoke(['init', job, 'full', list.path])
  const ledger = join(job, 'job.json')
  const state = JSON.parse(fs.readFileSync(ledger))
  for (const f of state.frames)
    f.prep = { preview: make(join(folder, f.id + '.jpg'), 'preview' + f.id), boxes: [] }
  make(ledger, JSON.stringify(state))
  const plate = make(join(folder, 'edit.png'), 'generated fixture')
  invoke(['add', job, 'A', plate.path])
  assert.match(invoke(['add', job, 'B', plate.path], false), /重复/)
  assert.match(invoke(['add', job, 'B', state.frames[0].prep.preview.path], false), /原素材/)
  assert.match(invoke(['package', job], false), /目检/)
  assert.match(invoke(['tune', job, 'A', '{"strength":9}'], false), /参数/)
  invoke(['tune', job, 'A', '{"strength":0.8}'])
  make(join(folder, 'A.NEF'), 'changed')
  assert.match(invoke(['prepare', job, 'A'], false), /校验失败/)
  assert.match(invoke(['status', job]), /"backgrounds":1/)
})
test('离线对比页与 ZIP 主版隔离', { skip: process.platform !== 'darwin' }, (t) => {
  const folder = temp(t),
    fn = (name) => make(join(folder, name), name)
  const frames = ['示例 01', 'Frame & 02'].map((id, k) => {
    const files = Object.fromEntries(
      ['full.jpg', 'before.png', 'after.png', 'proof.jpg'].map((n) => [n, fn(k + n)]),
    )
    return {
      id,
      mode: 'face',
      raw: { sha: 'test' },
      result: { width: 4200, height: 6300, files },
      alternate: k ? null : { files: { 'full.jpg': fn('alt.jpg'), 'after.png': fn('alt.png') } },
    }
  })
  const out = deliver(folder, frames, hash)
  const zip = join(out.folder, '原尺寸成片.zip')
  const entries = spawnSync('/usr/bin/tar', ['-tf', zip], {
    encoding: 'utf8',
    env: { ...process.env, LC_ALL: 'en_US.UTF-8' },
  })
  assert.equal(entries.stdout.trim(), frames.map((f) => f.id + '.jpg').join('\n'))
  assert.equal(hash(zip), out.zipSHA256)
  const html = fs.readFileSync(join(out.folder, '原尺寸对比.html'), 'utf8')
  assert.ok(!html.includes(folder))
  const nodes = {},
    document = {
      addEventListener() {},
      getElementById: (id) => (nodes[id] ??= { add() {}, parentElement: {} }),
    }
  vm.runInNewContext(html.match(/<script>([\s\S]*?)<\/script>/)[1], { document, Option: class {} })
  assert.equal(nodes.extra.hidden, false)
  assert.ok(fs.existsSync(join(out.folder, decodeURIComponent(nodes.extra.href))))
  nodes.next.onclick()
  assert.equal(nodes.extra.hidden, true)
  for (const path of [nodes.full.href, nodes.before.src, nodes.after.src, nodes.scene.src])
    assert.ok(fs.existsSync(join(out.folder, decodeURIComponent(path))))
  nodes.prev.onclick()
  assert.equal(nodes.pick.value, '0')
})
