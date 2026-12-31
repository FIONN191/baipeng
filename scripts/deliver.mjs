import fs from 'node:fs'
import { join } from 'node:path'
import { execFileSync } from 'node:child_process'
import { fileURLToPath } from 'node:url'

export function deliver(job, frames, hash) {
  // Never update an existing archive in place. Publish only after read-back.
  const dir = fs.mkdtempSync(join(job, '.packing-'))
  const main = join(dir, '成片')
  const view = join(dir, '对比')
  const extra = join(dir, 'AI细节补偿_另存')
  fs.mkdirSync(main)
  fs.mkdirSync(view)
  function copy(file, dest) {
    fs.copyFileSync(file.path, dest, fs.constants.COPYFILE_EXCL)
    if (hash(dest) !== file.sha) throw new Error('复制校验失败 ' + dest)
  }
  const manifest = []
  const names = []
  for (const f of frames) {
    const { id, result: r } = f
    const file = id + '.jpg'
    names.push(file)
    copy(r.files['full.jpg'], join(main, file))
    const slug = String(names.length).padStart(4, '0')
    const crop = Boolean(r.files['after.png'])
    copy(f.prep.preview, join(view, slug + '-input.jpg'))
    if (f.previous) copy(f.previous, join(view, slug + '-previous.jpg'))
    const b = f.prep.boxes
    // Center a scrollable, native-pixel view near the hairline. This uses the
    // delivered JPEG on demand, never an upsampled proof or a generated crop.
    let head
    if (b?.length >= 8) {
      const dx = (b[4] + b[6] - b[0] - b[2]) / 2
      const dy = (b[5] + b[7] - b[1] - b[3]) / 2
      head = [
        Math.round((b[0] + b[2] + b[4] + b[6]) / 4 + 0.95 * dy),
        Math.round((b[1] + b[3] + b[5] + b[7]) / 4 - 0.95 * dx),
      ]
    }
    for (const tag of ['before.png', 'after.png', 'proof.jpg']) {
      if (r.files[tag]) copy(r.files[tag], join(view, slug + '-' + tag))
    }
    if (f.alternate) {
      fs.mkdirSync(extra, { recursive: true })
      copy(f.alternate.files['full.jpg'], join(extra, id + '_AI.jpg'))
      copy(f.alternate.files['after.png'], join(view, slug + '-alt.png'))
    }
    manifest.push({
      id,
      slug,
      width: r.width,
      height: r.height,
      crop,
      head,
      previous: Boolean(f.previous),
      profile: r.profile,
      lightOnly: r.backgroundOnlyPass,
      alt: Boolean(f.alternate),
      before: f.base ? '已有成片' : 'RAW 显影',
      mode: f.mode,
      sha256: r.files['full.jpg'].sha,
      rawSHA256: f.raw.sha,
      generatedSHA256: f.plate?.sha,
      bytes: fs.statSync(join(main, file)).size,
    })
  }
  const json = JSON.stringify(manifest, null, 2)
  fs.writeFileSync(join(dir, '交付清单.json'), json + '\n')
  const template = fs.readFileSync(fileURLToPath(new URL('./viewer.html', import.meta.url)), 'utf8')
  const page = template.replace('/*FRAMES*/[]', () => json.replaceAll('<', '\\u003c'))
  fs.writeFileSync(join(dir, '原尺寸对比.html'), page)
  const zip = join(dir, '原尺寸成片.zip')
  const env = {
    ...process.env,
    COPYFILE_DISABLE: '1',
    LC_ALL: 'en_US.UTF-8',
    UNZIP: '',
    UNZIPOPT: '',
  }
  // Mark UTF-8 paths explicitly. Some unzip versions replace valid UTF-8 bytes when listing.
  execFileSync(
    '/usr/bin/tar',
    [
      '--format=zip',
      '--options=zip:compression=store,zip:hdrcharset=UTF-8',
      '--no-mac-metadata',
      '--null',
      '-cf',
      zip,
      '-T',
      '-',
    ],
    {
      cwd: main,
      env,
      input: names.join('\0') + '\0',
    },
  )
  execFileSync('/usr/bin/unzip', ['-tqq', zip], { env })
  const contents = execFileSync('/usr/bin/tar', ['-tf', zip], {
    env,
    encoding: 'utf8',
    maxBuffer: 8388608,
  }).trimEnd()
  if (contents.normalize('NFC') !== names.join('\n').normalize('NFC'))
    throw new Error('ZIP 文件名或数量不一致，请检查系统编码')
  const dest = join(job, '交付-' + dir.slice(-6))
  fs.renameSync(dir, dest)
  return { folder: dest, files: frames.length, zipSHA256: hash(join(dest, '原尺寸成片.zip')) }
}
