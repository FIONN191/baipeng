#!/usr/bin/env node
// Local, serial coordinator for a single shoot. ImageGen is called by the host.
import fs from 'node:fs'
import { createHash, randomUUID } from 'node:crypto'
import { execFileSync } from 'node:child_process'
import { join, dirname, parse, resolve } from 'node:path'
import { fileURLToPath } from 'node:url'
import { homedir } from 'node:os'
import { deliver } from './deliver.mjs'

process.umask(0o077)
const usage = [
  'node baipeng.mjs doctor',
  'node baipeng.mjs init JOB full|background|face|develop LIST.tsv [BASE_DIR]',
  'node baipeng.mjs revise NEW_JOB OLD_JOB [ID ...]',
  'node baipeng.mjs prepare|render|status JOB [ID ...]',
  'node baipeng.mjs add JOB ID IMAGEGEN_RESULT',
  'node baipeng.mjs mask JOB ID FILE.png|auto',
  'node baipeng.mjs tune JOB ID JSON',
  'node baipeng.mjs alt JOB ID AI_FACE_CROP',
  'node baipeng.mjs review JOB ID [ID ...]',
  'node baipeng.mjs package JOB',
].join('\n')
const [command, root, ...args] = process.argv.slice(2)
const here = dirname(fileURLToPath(import.meta.url))
const job = resolve(root || '.')
const ledger = join(job, 'job.json')
const stash = join(job, '工作')
const modes = ['full', 'background', 'face', 'develop']
const photo = /\.(cr2|cr3|crw|arw|nef|nrw|raf|dng|rw2|orf|pef|srw|3fr|iiq|rwl|mos)$/i
const raster = /\.(png|jpg|jpeg|tif|tiff)$/i
const log = console.log
const assert = (ok, msg) => {
  if (!ok) throw new Error(msg)
}
const read = (f) => fs.readFileSync(f, 'utf8')
const validID = (id) =>
  id &&
  !/^[.\-]|[\\/\x00-\x1f\x7f:*?"<>|]/.test(id) &&
  id.trim() === id &&
  Buffer.byteLength(id) < 208
const equalID = (a, b) => a.normalize('NFC').toLowerCase() === b.normalize('NFC').toLowerCase()
const bg = (f) => ['full', 'background'].includes(f.mode)
const detail = (f) => ['full', 'face'].includes(f.mode)
const sha = (data) => createHash('sha256').update(data).digest('hex')
function hash(path) {
  const sha256 = createHash('sha256'),
    buf = Buffer.allocUnsafe(1024 * 1024)
  const fd = fs.openSync(path, 'r')
  try {
    for (;;) {
      const n = fs.readSync(fd, buf, 0, buf.length, null)
      if (n === 0) break
      sha256.update(buf.subarray(0, n))
    }
    return sha256.digest('hex')
  } finally {
    fs.closeSync(fd)
  }
}
const tracked = (path) => ({ path: fs.realpathSync(path), sha: hash(path) })
function verify(t) {
  assert(
    t && fs.lstatSync(t.path).isFile() && hash(t.path) === t.sha,
    '校验失败，请恢复文件或另建版本 ' + t?.path,
  )
  return t.path
}
function call(tool, argv, options = {}) {
  try {
    return execFileSync(tool, argv, { encoding: 'utf8', stdio: ['pipe', 'pipe', 'pipe'], ...options })
  } catch (e) {
    throw new Error(e.stderr?.trim() || e.message)
  }
}
const sources = ['main.swift', 'Engine.h', 'Detail.cpp', 'Natural.inc']
const build = sha(
  [process.arch, process.platform, ...sources.map((f) => hash(join(here, f)))].join(':'),
).slice(0, 20)
function binary() {
  assert(
    process.platform === 'darwin' &&
      Number(call('/usr/bin/sw_vers', ['-productVersion']).split('.')[0]) >= 14,
    '需要 macOS 14 或更新版本',
  )
  const cache = join(homedir(), 'Library', 'Caches', 'baipeng')
  fs.mkdirSync(cache, { recursive: true })
  const exe = join(cache, 'engine-' + build)
  if (!fs.existsSync(exe)) {
    const tmp = fs.mkdtempSync(join(cache, 'build-'))
    const obj = join(tmp, 'Detail.o')
    call('/usr/bin/xcrun', ['clang++', '-std=c++17', '-O3', '-c', 'Detail.cpp', '-o', obj], {
      cwd: here,
    })
    call(
      '/usr/bin/xcrun',
      [
        'swiftc',
        '-O',
        '-import-objc-header',
        'Engine.h',
        'main.swift',
        obj,
        '-Xlinker',
        '-lc++',
        '-framework',
        'Accelerate',
        '-o',
        join(tmp, 'engine'),
      ],
      { cwd: here },
    )
    fs.renameSync(join(tmp, 'engine'), exe)
  }
  fs.accessSync(exe, fs.constants.X_OK)
  return exe
}
let state
function save() {
  const tmp = ledger + '.' + randomUUID()
  fs.writeFileSync(tmp, JSON.stringify(state, null, 2) + '\n', { flag: 'wx' })
  fs.renameSync(tmp, ledger)
}
function init() {
  const [mode, list, dir] = args
  assert(modes.includes(mode) && list && args.length <= 3, usage)
  assert(!dir || mode === 'face', '已有成片目录只用于 face')
  const from = dirname(resolve(list))
  const files = dir ? fs.readdirSync(dir).filter((v) => raster.test(v) && !v.startsWith('.')) : []
  const frames = []
  for (const row of read(list)
    .replace(/^\uFEFF/, '')
    .split(/\r?\n/)) {
    if (!row.trim() || row.startsWith('#')) continue
    const [name, exposure = '', original = '', ...extra] = row.split('\t')
    const raw = resolve(from, name)
    assert(photo.test(raw) && !extra.length, '需要真实 RAW 路径，可附 EV 和同名底片两列 ' + name)
    const id = parse(raw).name
    assert(validID(id) && !frames.some((o) => equalID(o.id, id)), '编号冲突或文件名不安全 ' + id)
    const ev = Number(exposure)
    assert(Number.isFinite(ev) && Math.abs(ev) <= 3, 'EV 应在 -3 到 3 之间')
    let base
    if (original) {
      assert(mode === 'face' && !dir, '单张已有成片仅用于未指定 BASE_DIR 的 face 任务')
      base = resolve(from, original)
    } else if (dir) {
      const hits = files.filter((n) => equalID(parse(n).name, id))
      assert(hits.length === 1, '无法唯一配对同名已有成片 ' + id)
      base = join(dir, hits[0])
    }
    if (base)
      assert(raster.test(base) && equalID(parse(base).name, id), '已有成片须与 RAW 同名 ' + id)
    const origin = tracked(raw)
    assert(
      photo.test(origin.path) && !frames.some((o) => o.raw.sha === origin.sha),
      'RAW 重复或格式异常 ' + id,
    )
    frames.push({ id, mode, raw: origin, base: base ? tracked(base) : undefined, ev, strength: 0.95 })
  }
  begin(frames)
}
function begin(frames) {
  assert(frames.length, '清单为空')
  assert(!fs.existsSync(job), '版本目录已存在。续跑请使用 status，新工作用新目录。')
  fs.mkdirSync(dirname(job), { recursive: true })
  fs.mkdirSync(job)
  fs.mkdirSync(stash)
  state = { version: 1, frames }
  save()
  log('已登记', frames.length, '张，任务目录', job)
}
// Reuse only same-frame inputs. A new job deliberately has no previous
// retouch coordinates, rendered output, approval or AI face alternative.
function revise() {
  const [source, ...ids] = args
  assert(source && !fs.existsSync(job), 'revise 需要新目录和原任务目录')
  const old = JSON.parse(read(join(source, 'job.json')))
  assert(old.version === 1 && Array.isArray(old.frames) && old.frames.length, '无效原任务')
  const list = ids.length ? ids : old.frames.map((f) => f.id)
  const originals = new Set(), edits = new Set(), frames = []
  for (const id of list) {
    const hits = old.frames.filter((f) => equalID(f.id, id))
    assert(validID(id) && hits.length === 1 && hits[0].id === id, '无法唯一匹配 ' + id)
    const f = hits[0]
    assert(bg(f) && !f.base && !originals.has(f.raw.sha), '需要独立的白棚 RAW ' + id)
    originals.add(f.raw.sha)
    assert(f.prep?.preview && Array.isArray(f.prep.boxes), '原任务未显影 ' + id)
    const { mode, raw, prep, ev, roi, strength } = f
    const previous = f.result?.files?.['proof.jpg']
    const item = { id, mode, raw, prep, ev, roi, strength, previous }
    if (f.plate) {
      assert(f.plate.previewSHA === prep.preview.sha, '生图输入与该张显影不一致 ' + id)
      assert(!edits.has(f.plate.sha) && f.plate.sha !== prep.preview.sha, '重复或无效生图 ' + id)
      edits.add(f.plate.sha)
      const { path, sha, previewSHA } = f.plate
      item.plate = { path, sha, previewSHA }
      // Historical same-shot light-only edits have no human silhouette.
      // Only accept an explicit marker on the existing matched record.
      if (f.result?.backgroundOnlyPass === true || f.plate.lightOnly === true)
        item.plate.lightOnly = true
    }
    check(item)
    frames.push(item)
  }
  // Keep all work assets independent of the prior job. RAW stays read-only.
  fs.mkdirSync(dirname(job), { recursive: true })
  const tmp = fs.mkdtempSync(join(dirname(job), '.revise-'))
  fs.mkdirSync(join(tmp, '工作'))
  for (const f of frames) {
    for (const [suffix, ref] of [
      ['preview.jpg', f.prep.preview], ['mask.png', f.prep.auto],
      ['edit.img', f.plate], ['previous.jpg', f.previous],
    ]) {
      if (!ref) continue
      const relative = join('工作', f.id + '-' + suffix)
      fs.copyFileSync(ref.path, join(tmp, relative), fs.constants.COPYFILE_EXCL)
      verify({ ...ref, path: join(tmp, relative) })
      ref.path = join(job, relative)
    }
  }
  fs.writeFileSync(join(tmp, 'job.json'), JSON.stringify({ version: 1, frames }, null, 2) + '\n')
  assert(!fs.existsSync(job), '新版本目录已被占用')
  fs.renameSync(tmp, job)
  log('已建白棚新版', frames.length, '张，已复用当张生图', edits.size, '张，待逐张核对修补范围')
}
function frame(id) {
  const f = state.frames.find((o) => o.id === id)
  assert(f, '编号不在清单内 ' + id)
  return f
}
function attach(f, kind, path) {
  assert(fs.statSync(path).isFile() && fs.statSync(path).size > 0, '文件为空或路径无效')
  const sha = hash(path)
  if (kind !== 'mask') {
    for (const g of state.frames) {
      assert(
        ![
          g.raw,
          g.base,
          g.prep?.preview,
          g.previous,
          g.result?.files['proof.jpg'],
          g.result?.files['full.jpg'],
          g.result?.files['before.png'],
        ].some((t) => t?.sha === sha),
        '不可直接登记原素材、预览或主版',
      )
      for (const key of ['plate', 'ai']) {
        assert((g === f && key === kind) || g[key]?.sha !== sha, '检测到重复使用生成图 ' + g.id)
      }
    }
  }
  const target = join(stash, kind + '-' + sha + '.img')
  if (!fs.existsSync(target)) fs.copyFileSync(path, target, fs.constants.COPYFILE_EXCL)
  const file = { path: target, sha }
  verify(file)
  return file
}
function invalidate(f, prep = false) {
  delete f.result
  delete f.alternate
  delete f.ai
  delete f.reviewed
  delete f.error
  if (prep) delete f.prep
}
function tune(f, text) {
  const changes = JSON.parse(text)
  assert(changes && typeof changes === 'object' && !Array.isArray(changes), '需要 JSON 对象')
  for (const [key, value] of Object.entries(changes)) {
    let ok = false
    switch (key) {
      case 'roi':
        ok =
          value === null ||
          (Array.isArray(value) && value.length === 4 && value.every(Number.isSafeInteger))
        break
      case 'ev':
        ok = Number.isFinite(value) && Math.abs(value) <= 3
        break
      case 'highlights':
        ok = f.mode === 'full' && ['auto', 'standard', 'protect'].includes(value)
        break
      case 'strength':
        ok = detail(f) && Number.isFinite(value) && value > 0 && value <= 1.3
        break
      case 'repairs':
      case 'fixes':
        ok =
          bg(f) &&
          Array.isArray(value) &&
          value.every(
            (a) =>
              Array.isArray(a) &&
              a.length === 6 &&
              a.every((n) => Number.isFinite(n) && n >= 0 && n <= 1) &&
              a[4] > 0 &&
              a[4] <= 0.25 &&
              (key === 'fixes' || (a[0] < a[2] && a[1] < a[3])) &&
              [0, 1].includes(a[5]),
          )
        break
      default:
        break
    }
    assert(ok, '未知设置或参数越界 ' + key)
  }
  invalidate(f, 'roi' in changes || 'ev' in changes)
  if ('ev' in changes && !f.base) delete f.plate
  Object.assign(f, changes)
  save()
}
function stage(f) {
  if (!f.prep) return '待显影'
  if (detail(f) && !f.prep.boxes.length) return '待重定位人脸'
  if (bg(f) && !f.plate) return '待逐张生图'
  if (bg(f) && !f.mask && !f.prep.auto) return '待蒙版'
  if (!f.result) return '待合成'
  return f.reviewed ? '已目检' : '待目检'
}
function check(f) {
  verify(f.raw)
  if (f.base) verify(f.base)
  if (f.prep) {
    verify(f.prep.preview)
    if (f.prep.auto && !f.mask) verify(f.prep.auto)
  }
  if (f.plate && f.prep)
    assert(f.plate.previewSHA === f.prep.preview.sha, '请核实本帧显影并重新登记生图 ' + f.id)
  for (const t of [f.mask, f.plate, f.ai, f.previous]) if (t) verify(t)
  for (const r of [f.result, f.alternate]) if (r) for (const t of Object.values(r.files)) verify(t)
}
function engine(f, task, ai) {
  const work = fs.mkdtempSync(join(stash, f.id + '-'))
  if (task === 'render') {
    fs.mkdirSync(join(work, 'render'))
    if (bg(f) && !f.mask) fs.copyFileSync(f.prep.auto.path, join(work, 'mask.png'))
  }
  const req = {
    task,
    work,
    mode: f.mode,
    raw: f.raw.path,
    base: f.base?.path,
    ev: f.ev,
    strength: f.strength,
    boxes: f.prep?.boxes,
    roi: f.roi,
    mask: f.mask?.path,
    plate: f.plate?.path,
    backgroundOnlyPass: f.plate?.lightOnly === true,
    ai: ai?.path,
    highlights: f.highlights,
    fixes: f.fixes,
    repairs: f.repairs,
  }
  const meta = JSON.parse(call(binary(), [], { input: JSON.stringify(req) }))
  if (task === 'prepare')
    return {
      ...meta,
      preview: tracked(join(work, 'preview.jpg')),
      auto: meta.autoMask ? tracked(join(work, 'mask.png')) : undefined,
    }
  assert(f.prep.width === meta.width && f.prep.height === meta.height, '成片尺寸不一致')
  const names = ['full.jpg', 'proof.jpg']
  if (bg(f)) names.push('matte.png', 'repair.png')
  if (f.prep.boxes.length) names.push('before.png', 'after.png')
  const files = Object.fromEntries(names.map((n) => [n, tracked(join(work, 'render', n))]))
  return { build, ...meta, files }
}
function report(f) {
  const r = f.result
  const notes = []
  if (r && bg(f)) {
    notes.push(r.profile === 'natural-v4' ? '实拍光影 v04 · 复核发丝和高光' : r.profile === 'background-only' ? '仅清背景' : '既有版本，重修请用 revise')
    if (r.protectedOverlap) notes.push('修补触及保护区')
    if (r.highlightRisk) notes.push('检查前景高光')
    if (r.darkBorder > r.width * r.height * 0.00004) notes.push('核对边缘暗物')
    if (r.backgroundOnlyPass) notes.push('复用同帧棚光')
    if (r.profile && !r.repairedPixels) notes.push('未大面积修补，请确认画面无杂物')
  }
  log(
    f.id,
    stage(f),
    f.error || '',
    f.prep?.preview.path || '',
    f.result?.files['proof.jpg'].path || '',
    f.result?.heavy ? '重度失焦候选，请看裁片' : '',
    notes.join(' · '),
  )
}
function batch(items) {
  let failed = 0
  for (const f of items) {
    try {
      if (command !== 'status') {
        check(f)
        delete f.error
      }
      if (command === 'prepare' && !f.prep) f.prep = engine(f, 'prepare')
      if (command === 'render' && !f.result) {
        assert(stage(f) === '待合成', stage(f))
        f.result = engine(f, 'render')
      }
      if (command === 'review') {
        assert(f.result, '还没有主版')
        f.reviewed = new Date().toISOString()
      }
      if (command !== 'status') delete f.error
    } catch (error) {
      f.error = error.message
      failed++
    }
    if (command !== 'status') save()
    report(f)
  }
  log(
    JSON.stringify({
      total: state.frames.length,
      prepared: state.frames.filter((f) => f.prep).length,
      backgrounds: state.frames.filter((f) => f.plate).length,
      rendered: state.frames.filter((f) => f.result).length,
      reviewed: state.frames.filter((f) => f.reviewed).length,
      alternates: state.frames.filter((f) => f.alternate).length,
      failed,
    }),
  )
  if (failed) process.exitCode = 1
}
function main() {
  if (!command || ['-h', '--help', 'help'].includes(command)) return log(usage)
  if (command === 'doctor') return log('本机引擎已就绪', binary())
  assert(root, usage)
  if (command === 'init') return init()
  if (command === 'revise') return revise()
  state = JSON.parse(read(ledger))
  assert(
    state.version === 1 &&
      state.frames?.length &&
      state.frames.every((f) => validID(f.id) && modes.includes(f.mode)),
    '无效任务',
  )
  if (command === 'package') {
    const plates = state.frames
      .filter(bg)
      .map((f) => f.plate?.sha)
      .filter(Boolean)
    assert(new Set(plates).size === plates.length, '登记中发现重复背景')

    assert(!args.length, usage)
    for (const f of state.frames) {
      assert(
        !f.error &&
          f.reviewed &&
          f.result &&
          (!bg(f) || f.plate) &&
          (!detail(f) || f.result.changed > 0),
        '尚未完成或未目检 ' + f.id,
      )
      check(f)
    }
    return log('已打包并验证', deliver(job, state.frames, hash))
  }
  if (['prepare', 'render', 'review', 'status'].includes(command)) {
    assert(command !== 'review' || args.length, '请逐一指定已实际目检的编号')
    return batch(args.length ? args.map(frame) : state.frames)
  }
  assert(args.length === 2, usage)
  const f = frame(args[0]),
    value = args[1]
  if (command === 'tune') tune(f, value)
  else if (command === 'add' || command === 'mask') {
    assert(bg(f) && f.prep, '先在背景模式中 prepare')
    const key = command === 'add' ? 'plate' : 'mask'
    verify(f.raw)
    verify(f.prep.preview)
    const file = key === 'mask' && value === 'auto' ? undefined : attach(f, key, value)
    if (file?.sha !== f[key]?.sha || (key === 'plate' && f.plate?.previewSHA !== f.prep.preview.sha)) {
      invalidate(f)
      f[key] = file
      if (key === 'plate') f.plate.previewSHA = f.prep.preview.sha
      save()
    }
  } else if (command === 'alt') {
    assert(detail(f) && f.result, '先完成脸部主版')
    check(f)
    const file = attach(f, 'ai', value)
    f.alternate = engine(f, 'render', file)
    f.ai = file
    delete f.reviewed
    save()
    log('AI 补偿版另存', f.alternate.files['full.jpg'].path)
  } else throw new Error(usage)
  report(f)
}
try {
  main()
} catch (e) {
  console.error(e.message)
  process.exitCode = 1
}
