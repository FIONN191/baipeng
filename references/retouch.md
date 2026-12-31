# 逐张编辑与检查

## 画面目标

默认采用明亮、有层次的实拍光影 v04。观察当张墙面亮暗方向、墙地过渡和鞋底、椅脚、道具的阴影。白墙可接近中性白，靠近人物、地面和边角允许逐渐收暗。无需让每一处都接近纯白。黑发和深衣保留暗部层次，白衣有褶皱和透光感。相机视角、倾斜、头顶留白、人物比例和脚底位置保持不变。

## 每张一次独立编辑

1. 用宿主的看图工具逐张打开本次 `preview.jpg`。写下这张的需清除物和需保护物。涉及多种构图时单独描述。椅子、花、伞或行李箱可能是拍摄道具。根据画面和用户要求判断。
2. 在 Codex 使用内置 `image_gen` 图像编辑，`referenced_image_paths` 只传正在编辑的该帧路径。其他宿主使用其可用且符合用户指定的内置编辑能力。不要把上一张成片传入下一张，不要用参考图中的人换脸，不要把整组送到外部网站。
3. 返回单幅同方向照片，查看后登记对应编号。构图变化、裁掉鞋跟、复制主体、结构错位、丢失道具或背景灰脏时重做当前编号。

可按单张内容改写以下提示词。

> 只编辑本张实拍照片的背景。移除【位置与杂物】，沿实拍光向和透视补齐明亮自然的无缝白棚。保留墙面微妙明暗、地面反光和【接地点】原有的接触阴影与柔和投影。保留【人物及实际道具】原来的构图、位置、大小、姿势、五官、服装和发丝。碎发与发缝自然透出同一面棚墙，避免白圈、硬切和蓝灰色边。保持原画幅比例、头顶留白和焦距感。不要新增文字、图案、其他人或投影。返回一张完整照片。

> Edit only the background of this single studio photograph. Remove [objects and locations]. Extend the bright seamless white studio following the original light direction and perspective. Keep the wall's gentle falloff, floor reflections and the original contact and cast shadows at [contact points]. Preserve the composition, placement, scale, pose, face, clothes and fine hair of [subject and props]. The same wall should show naturally through flyaways and gaps in the hair. Avoid white halos, hard cutouts and blue-gray fringes. Keep the aspect ratio, headroom and lens perspective. Add no text, graphics, people or shadows. Return one complete photograph.

## 保留头发和真实光影

1. 以当张全分辨率显影为底。排除主体和杂物，测量周围白墙的亮度与偏色，用同帧生图的中性样本参考大范围棚光。沿原片的光向提亮，保持真实投影的方向、浓淡与虚实。空中抬起的鞋不应凭空增加接触影。
2. 蒙版用于保护主体和限制局部修补。只标记需要清理的位置。手指与杯沿、透明椅、金属椅腿、鞋尖、花瓣等交叠处，先缩小修补范围，再用原图分辨率的笔画或手工蒙版修正。保留道具随景深产生的自然虚化。不要沿整个人物边缘统一擦除或羽化。
3. `full` 整幅使用同一条响应曲线，按亮度压缩高光。双眼间距只用于限制窄青边校正范围。按每个像素的亮度连续校正发束与发缝，减少冷色棚墙在发缝里的残留。仅在亮墙和暗发交界减淡窄青边，不对边缘加锐或模糊。检查发顶与耳侧能否看到原来的细发、发间底色是否和外墙协调。额前道具、彩色假发、白发或侧脸需核对实际色彩，不能把真实发色当色边。
4. 若仍像抠图，先比较同帧 RAW 显影和主版。看 `repair.png` 是否误盖头发，再看 `matte.png` 和 `repairs` 的范围。修补碰到碎发时先让出发边，重新检查局部棚光。整片墙过亮先检查高光保护和 RAW 曝光。参考图光向不符时重做当张参考。禁止抹去碎发、统一贴纯白底、按轮廓画光圈或用假阴影弥补。

## 对焦偏软

- 核对机身 RAW 显影、原尺寸成片、实际传输文件各自的像素和眼部等比例裁片。不要从聊天预览或几 MB 的大小推断原图清晰度。纯白背景常使 JPEG 更小，文件传输优先给已核验的 ZIP。
- 优先改善左右眼、睫毛、眉毛和眼线，嘴唇少量。主版从同帧低锐化 16 位 RAW 提取亮度细节，按两眼各自的梯度和噪声调节反卷积，限制局部光晕和过冲。与旧版混合前核对尺寸和眼部纹理对齐。保留表情、虹膜颜色、妆面、皮肤纹理，不做全图强锐化、磨皮或重塑。
- 两眼都严重虚焦时，标注缺失细节不能可靠恢复。若明确允许 AI 补偿，按下面提示词编辑该帧未增强的 570 × 530 原生裁片。若有必要且获授权，可以同一人物、同妆造的邻近清晰帧作纹理参考，禁止转移姿态或五官。合成只借对齐后的受限高频，另存，说明有推测成分。

> 编辑第一张脸部裁片，保持原画幅和眼睛位置。保持人物身份、表情、视线、妆容、睫毛走向、瞳色与光照。小幅改善失焦带来的睫毛、眼线和唇缘模糊，皮肤保留真实细节。不要放大眼睛、改变嘴形、改变脸型、美白、添加高光或磨皮。返回同构图单幅照片。

> Edit the first face crop at the original framing and eye positions. Keep the person's identity, expression, gaze, makeup, eyelash direction, iris color and lighting. Gently reduce defocus on eyelashes, eyeliner and lip edges. Keep real skin texture. Do not enlarge the eyes, reshape the lips or face, whiten skin, add highlights or smooth the skin. Return a single image with the same composition.

## 逐张复核

- 全图检查顶部、四角、墙地过渡、残留反光板、门缝和黑帘。确保人物没有悬空或双重阴影，鞋子与椅架实际落地。
- 放大检查发丝间隙、肩带、项链、手指、裙边、花瓣及细杆的断裂、白边、色边、重影和硬切。小错用 `fixes`，复杂边缘改灰度蒙版。背景方向或姿态不符则重做当张生图。
- 100% 检查真实输出的双眼裁片与底片。不得出现双眼线、光晕、口红溢色、过锐皮肤、同一人物跨图变脸。未通过就退回上一环节，记录具体原因。
- 主版和补偿版名称、张数、尺寸、文件及链接对应一致。预览清楚标成预览，给用户能打开的原尺寸路径。对范围内确实无法修复的照片如实说明，不以筛选代替修复。
