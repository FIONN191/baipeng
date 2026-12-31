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
      prep: { preview: fn(k + '-input.jpg'), boxes: [60, 50, 80, 70, 120, 50, 140, 70] },
      previous: k ? undefined : fn('previous.jpg'),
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
      getElementById: (id) => (nodes[id] ??= {
        add() {}, parentElement: {}, setAttribute() {}, style: { setProperty() {} },
        classList: { toggle() {} }, clientWidth: 120, clientHeight: 120,
      }),
    }
  vm.runInNewContext(html.match(/<script>([\s\S]*?)<\/script>/)[1], { document, Option: class {} })
  assert.equal(nodes.extra.hidden, false)
  assert.match(nodes.source.src, /-previous.jpg$/)
  nodes.reference.onclick()
  assert.match(nodes.source.src, /-input.jpg$/)
  nodes.switch.onclick()
  nodes.divider.oninput({ target: { value: 30 } })
  nodes.hair.onclick()
  assert.equal(nodes.native.src, nodes.full.href)
  assert.equal(nodes.native.width, 4200)
  assert.ok(fs.existsSync(join(out.folder, decodeURIComponent(nodes.extra.href))))
  nodes.next.onclick()
  assert.equal(nodes.extra.hidden, true)
  assert.equal(nodes.reference.hidden, true)
  assert.equal(nodes.native.src, nodes.full.href)
  for (const path of [nodes.full.href, nodes.before.src, nodes.after.src, nodes.scene.src, nodes.source.src])
    assert.ok(fs.existsSync(join(out.folder, decodeURIComponent(path))))
  nodes.prev.onclick()
  assert.equal(nodes.pick.value, '0')
})

test('重修仅复用经校验的同帧输入，隔离旧蒙版、坐标和审批', (t) => {
  const dir = temp(t), first = join(dir, 'original'), next = join(dir, 'out', 'new')
  make(join(dir, 'C.NEF'), 'raw')
  const list = make(join(dir, 'list.tsv'), 'C.NEF\n')
  invoke(['init', first, 'full', list.path])
  const ledger = join(first, 'job.json')
  const old = JSON.parse(fs.readFileSync(ledger))
  const f = old.frames[0]
  f.prep = {
    boxes: [], auto: make(join(dir, 'mask'), 'matte'),
    preview: make(join(dir, 'src'), 'input'),
  }
  f.plate = { ...make(join(dir, 'img'), 'edit'), previewSHA: 'different' }
  f.fixes = [[0, 0, 1, 1, 0.1, 0]]
  f.repairs = [[0, 0, 1, 1, 0.1, 1]]
  f.result = { files: { 'proof.jpg': make(join(dir, 'previous'), 'old proof') } }
  f.reviewed = 'old'
  make(ledger, JSON.stringify(old))
  assert.match(invoke(['revise', next, first], false), /显影不一致/)
  assert.ok(!fs.existsSync(next))
  f.plate.previewSHA = f.prep.preview.sha
  const originalHash = make(ledger, JSON.stringify(old)).sha
  assert.match(invoke(['revise', next, first, 'C', 'C'], false), /独立/)
  invoke(['revise', next, first])
  const result = JSON.parse(fs.readFileSync(join(next, 'job.json'))).frames[0]
  assert.equal(result.raw.sha, f.raw.sha)
  assert.equal(result.plate.previewSHA, f.prep.preview.sha)
  assert.equal(result.previous.sha, f.result.files['proof.jpg'].sha)
  for (const key of ['repairs', 'reviewed', 'result', 'fixes', 'ai', 'alternate'])
    assert.ok(!(key in result))
  for (const file of [result.plate, result.previous, result.prep.auto, result.prep.preview]) {
    assert.ok(file.path.startsWith(join(next, '工作')))
    assert.equal(hash(file.path), file.sha)
  }
  assert.match(invoke(['add', next, 'C', result.previous.path], false), /原素材/)
  assert.match(invoke(['tune', next, 'C', '{"repairs":[[0.6,0,0.1,1,0.1,0]]}'], false), /越界/)
  invoke(['tune', next, 'C', '{"repairs":[[0,0,0.1,0.2,0.03,1]],"fixes":[[0,0,0,0,0.01,1]]}'])
  assert.equal(JSON.parse(fs.readFileSync(join(next, 'job.json'))).frames[0].repairs.length, 1)
  assert.match(invoke(['tune', next, 'C', '{"highlights":"bad"}'], false), /越界/)
  for (const highlights of ['protect', 'standard', 'auto']) {
    invoke(['tune', next, 'C', JSON.stringify({ highlights })])
    const frame = JSON.parse(fs.readFileSync(join(next, 'job.json'))).frames[0]
    assert.equal(frame.highlights, highlights)
    assert.ok(frame.plate && frame.prep && !frame.result && !frame.reviewed)
  }
  invoke(['tune', next, 'C', '{"ev":0.25}'])
  const changed = JSON.parse(fs.readFileSync(join(next, 'job.json'))).frames[0]
  assert.ok(!changed.prep && !changed.plate)
  assert.equal(hash(ledger), originalHash)
})

test('原生合成保留接触影和碎发，仅在标记区域修补', { skip: process.platform !== 'darwin' }, (t) => {
  const exe = join(temp(t), 'native')
  const src = fileURLToPath(new URL('../scripts/Detail.cpp', import.meta.url))
  const fixture = fileURLToPath(new URL('natural.cpp', import.meta.url))
  const build = spawnSync('/usr/bin/xcrun', [
    'clang++', '-std=c++17', '-O1', fixture, src, '-framework', 'Accelerate', '-o', exe,
  ], { encoding: 'utf8' })
  assert.equal(build.status, 0, build.stderr)
  const run = spawnSync(exe, [], { encoding: 'utf8' })
  assert.equal(run.status, 0, run.stderr)
})
