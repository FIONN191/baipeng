# 执行手册

## 工具和资料位置

本地引擎支持 macOS 14 及以上、Node.js 20 及以上、Xcode Command Line Tools。使用系统 Core Image 解码 RAW、Vision 识别前景和脸、Accelerate 处理局部频率。机器必须支持该机型的 RAW。首次使用会编译到用户缓存，不需要 npm 依赖。内置生图由会话宿主调用，脚本不联网。

用当前 `SKILL.md` 所在目录作为 `SKILL_DIR`。示例按 Codex 独立安装目录书写。Claude Code 端换成其实际目录。请按项目填入工作根目录、清单、照片编号等变量。

```sh
SKILL_DIR="$HOME/.codex/skills/baipeng"
BP="$SKILL_DIR/scripts/baipeng.mjs"
node "$BP" doctor
JOB="$OUT/白棚_v01"
LIST="$OUT/白棚_v01.tsv"
```

`OUT` 为交付根目录，可以是「P 图后」。`JOB` 必须是新目录，恢复已有工作直接用 `status`。同一任务串行写入。任务目录含绝对路径、照片和定位信息，仅限本机。不要把它建在技能仓库里。

1. 列出原片目录第一层的 RAW，与同名相机 JPG 配对。根据现有分组、拍摄时间段和缩略图确定白棚边界，单独核对切换场景、空椅、暗帧。禁止误用其他服装组、参考图、已有输出和 RAW 内嵌缩略图。
2. 由执行者建立 UTF-8 无表头 TSV，每个范围内 RAW 一行。第一列为路径，第二列可填显影 EV，默认 0。第三列可填 `face` 模式同名旧成片路径。用制表符分隔，路径相对清单或为绝对路径。不展开波浪号。若同名原片来自多台相机，拆分任务防止碰撞。清单缺失或多配对要先核对，不能静默跳过。
3. 确认输入全是白棚时，可在上层目录生成清单。下例只登记当前层，不递归。混合场景先按已核实的范围限定路径，不直接套用全目录。

```sh
node --input-type=module - "$RAW_DIR" "$LIST" <<'JS'
import fs from 'node:fs'
import path from 'node:path'
const [dir,list] = process.argv.slice(2)
const files = fs.readdirSync(dir,{withFileTypes:true})
  .filter(d=>d.isFile() && !d.name.startsWith('.') && /\.(cr2|cr3|arw|nef|raf|dng|rw2|orf|pef)$/i.test(d.name))
  .map(d=>path.resolve(dir,d.name)).sort((a,b)=>a.localeCompare(b,'zh',{numeric:true}))
if (!files.length) throw Error('没有找到 RAW')
fs.writeFileSync(list,files.join('\n')+'\n',{flag:'wx',mode:0o600})
console.log(files.length)
JS
```

## 逐张执行

下表每个版本只选一个入口。`BASE` 是原尺寸旧成片目录，按 RAW 主文件名一一配对，支持 JPG、PNG、TIFF。旧版若裁切、液化移动五官或方向不同，先找几何一致的底片。缺旧版时，`face` 也可以直接用 RAW 显影作为底片，先确认符合需求。

|本次请求|命令|
|---|---|
|清理白棚并增强脸部|`node "$BP" init "$JOB" full "$LIST"`|
|只换背景，保留原人物|`node "$BP" init "$JOB" background "$LIST"`|
|在原尺寸旧版上只增强脸部|`node "$BP" init "$JOB" face "$LIST" "$BASE"`|
|只增强 RAW 的脸部，或在第三列逐张配对|`node "$BP" init "$JOB" face "$LIST"`|
|只做自然显影|`node "$BP" init "$JOB" develop "$LIST"`|

```sh
node "$BP" prepare "$JOB"
node "$BP" status "$JOB"
```

准备完毕后，状态行给出每张实际预览路径。`ID` 为清单中不含扩展名的完整文件名。`job.json` 中 `prep.preview.path` 是编辑输入，`prep.auto.path` 是初始蒙版。先看预览的肤色、高光、曝光和白平衡，过曝先调 EV。以不同构图检查参数，再覆盖全组。不得把测试张数当作交付范围。

### 需要换背景时

按 [编辑规范](retouch.md) 逐张查看并调用内置生图。返回图保留人物和构图，不能是空棚。拿到可读图片文件即登记，查看比例和道具对应关系。工具只给图像而无本地文件时，使用宿主提供的保存方式导出原始返回文件。无法取到文件就记录具体编号，保留队列。不以聊天截图代替。

```sh
node "$BP" add "$JOB" "$ID" "$RESULT"
node "$BP" render "$JOB" "$ID"
```

`add` 会缓存返回图的副本、输入摘要和输出摘要，拒绝字节相同的跨图返回结果。哈希无法证明两张重新编码的图片源自不同生成请求，必须由执行者核对当张来源。旧任务只复用能确认对应该照片的逐张编辑结果。重新登记不同返回图会清除该张旧的完成状态，保留历史文件。

### 仅显影或修脸时

直接执行 `node "$BP" render "$JOB"`。也可给 `prepare`、`render`、`status` 追加一个或多个编号。批量遇到缺件会继续处理其他照片并返回非零退出码。重跑已完成项只检查原件及结果的文件摘要，不重复生成。`status` 用于查看登记状态，打包前会重新验算。所有原件只读。

### 局部纠正和恢复

以下是互相独立的示例。坐标必须从该张实际图像测量。修改后按需再 `prepare`，再 `render` 并重新查看。执行者负责检查和修补，无须把逐张审核交给用户。

```sh
node "$BP" tune "$JOB" "$ID" '{"ev":-0.30}'
node "$BP" tune "$JOB" "$ID" '{"roi":[1100,820,880,900]}'
node "$BP" tune "$JOB" "$ID" '{"strength":0.8}'
node "$BP" tune "$JOB" "$ID" '{"fixes":[[0.09,0.42,0.10,0.54,0.008,0],[0.57,0.62,0.57,0.65,0.002,1]]}'
node "$BP" mask "$JOB" "$ID" "$GRAY_PNG"
node "$BP" mask "$JOB" "$ID" auto
```

- `ev` 在 −3 至 3 之间，调整原片显影后重新准备。在背景模式中原始生图输入随之改变，须重新单独编辑。
- `roi` 为方向校正后的原尺寸左上角 x、y、宽、高，框住完整人脸和适当头发，不要只框眼睛。用 `null` 还原自动检测。单张只增强一张脸，多人合影不能当作自动完成。定位失败先重试该张。没有可见面部的照片单独做背景，注明无可增强的脸。
- `strength` 默认 0.95，允许大于 0 且不超过 1.3。出现白边、粗硬眼线或颗粒突兀先降低。不能用提高强度解决错误配对。
- `fixes` 是该帧完整的笔画数组，每笔为起点 x、y，终点 x、y，半径，目标。坐标以左上角为原点，x 除图宽，y 除图高，半径除短边，目标 0 擦回背景，1 恢复原片。小区域可让起终点重合，`[]` 清空。位置在最终蒙版中复查。
- 复杂边缘可提供与原图同方向、同比例、无透明通道的灰度 PNG，白色保护原件，黑色显示生成背景，灰色控制过渡。手工蒙版取代自动道具恢复，须画入所需道具和接触阴影。手动修订可从工作区的 `render/matte.png` 另存开始，勿原地改动受校验文件。
- 只有用户同意生成式修脸时，才用 `result.files["before.png"].path` 的裁片按编辑规范逐张生成同构图的增强图，执行 `node "$BP" alt "$JOB" "$ID" "$AI_CROP"`。对齐或观感不合格时重新处理或用 `tune` 保留原强度清掉另存版后重新合成。上次正式交付不受影响。

## 核验和交付

查看 `result.files` 的 `proof.jpg`、`full.jpg`、`before.png`、`after.png`，检查生成图与 `matte.png` 中的边缘，另存版看 `alternate.files`。比较页的局部图直接从全分辨率底片及重新打开的成片截取。没有检测到脸且本次只做显影或背景时，只显示构图和全尺寸入口。

```sh
node "$BP" review "$JOB" "$ID"
node "$BP" status "$JOB"
node "$BP" package "$JOB"
```

`review` 只登记执行者实际看过并通过的编号，可以追加多个。全组核对清单后 `package` 新建独立交付目录，验证原件、成片、文件数量和 ZIP 完整性。不要把工作目录和任务清单发送给客户。用系统工具核对横竖图像素和 sRGB，打开比较页检查关联。主版 JPEG 质量 0.99，重新编码可能产生细微差异。ZIP 只装主版 JPEG，保留原始编号。AI 补偿、对比裁片、主版和核验用的清单分开保存。

中断时用同一个 `JOB`，从 `status` 的缺口继续。再次生成前先查有无上次成功返回但未登记的图片。只在确实缺能力时说明受阻环节，例如没有宿主生图、机型无法解码。可先完成其他编号、非生成阶段和原尺寸局部检查。若已有其他经授权的 RAW 工具，可等效执行显影、蒙版合成、局部清晰度与读回核验，清楚标注工具和差异。
